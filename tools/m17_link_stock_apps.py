#!/usr/bin/env python3
"""Relink each migrated external app against a verified, unmodified upstream M0.
Do not publish binaries when the reference or any link check fails."""
import hashlib
import pathlib
import re
import struct
import subprocess
import sys
import traceback

stock, custom, output = map(pathlib.Path, sys.argv[1:])
official = (stock / "official_hpro.bin").read_bytes()
sbuild = stock / "build/firmware"
cbuild = custom / "build/firmware"
reference = sbuild / "application/application.elf"
m0 = (sbuild / "application/application.bin").read_bytes()
rebuilt = (sbuild / "portapack-mayhem-firmware.bin").read_bytes()
expected = int(hashlib.md5(b"n_261211\n").hexdigest()[:8], 16)
apps = {"ble_rx_plus": b"PBTR", "wifi_analyzer": b"PSPE", "looking_glass_plus": b"PSPE"}
output.mkdir(parents=True, exist_ok=True)
work = output / "diagnostic"
work.mkdir(exist_ok=True)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def run(*args):
    print("+", " ".join(map(str,args)), flush=True)
    try:
        return subprocess.check_output([str(a) for a in args], stderr=subprocess.STDOUT, text=True)
    except subprocess.CalledProcessError as exc:
        print(exc.output, flush=True)
        raise

def require(condition, message):
    if not condition:
        raise RuntimeError(message)

def symbols(elf):
    out = {}
    for line in run("arm-none-eabi-readelf", "-sW", elf).splitlines():
        fields = line.split()
        if len(fields) >= 8 and fields[0].endswith(":") and fields[0][:-1].isdigit():
            _, val, size, typ, bind, vis, ndx, name = fields[:8]
            if name and ndx != "UND" and bind in ("GLOBAL", "WEAK"):
                out[name] = (int(val,16), int(size), typ, ndx)
    return out

print("Official HPro SHA256", sha(official))
print("Unmodified rebuilt HPro SHA256", sha(rebuilt))
print("Unmodified M0 bytes", len(m0), "SHA256", sha(m0))
require(len(official)==4194304 and len(rebuilt)==4194304, "Incorrect HPro firmware size")
require(rebuilt.startswith(m0), "M0 image is not the rebuilt flash prefix")
if not official.startswith(m0):
    other = official[:len(m0)]
    first = next((i for i,(a,b) in enumerate(zip(m0,other)) if a!=b),0)
    changed = sum(a!=b for a,b in zip(m0,other))
    for i, (a, b) in enumerate(zip(m0, other)):
        if a != b and i < first + 128:
            print(f"  M0 offset {i:#x}: rebuilt={a:#04x} official={b:#04x}")
    print("Rebuilt shell timestamp bytes:", repr(m0[0xbbb0f:0xbbb3f]))
    print("Official shell timestamp bytes:", repr(other[0xbbb0f:0xbbb3f]))
    raise RuntimeError(f"Stock M0 cannot be verified: {changed} differing bytes, first at {first:#x}. No apps released.")
print("STOCK M0 VERIFIED: exact byte-for-byte match with installed release")
# Require the complete flash to match too: baseband, persistent ABI and FPGA are not guessed.
if official != rebuilt:
    changed = [i for i,(a,b) in enumerate(zip(official,rebuilt)) if a!=b]
    print(f"Complete flash difference: {len(changed)} bytes; first offsets: {[hex(i) for i in changed[:32]]}")
    raise RuntimeError("Complete stock flash differs even though M0 matches; no app release")
print("FULL STOCK FLASH VERIFIED")
stock_symbols = symbols(reference)
# The two retained private functions have been checked against the exact
# stock ELF/disassembly. Neither is a constant-propagation clone.
verified_private = {
    "_ZN8basebandL12send_messageEPK7Message.lto_priv.0": (0x7cb55, 48),
    "_ZN3lcd12_GLOBAL__N_136lcd_vertical_scrolling_start_addressEj.lto_priv.0": (0x8a1a5, 26),
}
for name, (addr, size) in verified_private.items():
    require(name in stock_symbols and stock_symbols[name][:3] == (addr, size, "FUNC"),
            "Unexpected stock private function: " + name)
require(sha(official) == "02a9f38cedcea11d699525880f445c6f709d554cc16f9a8116573bf95e9f7abc",
        "Wrong reference release")
# Link with the original reference ELF as an address-only input. The M0 is not rebuilt with
# custom source dependencies. All undefined references must resolve from that ELF, or fail.
# All code/rodata/static state emitted by each app's own translation units stays in its own RAM.
def link_app(app, tag):
    m4 = (sbuild / "baseband" / (tag.decode()+".bin")).read_bytes()
    require(len(m4)%4==0, app+": unaligned M4")
    # The loader copies the M4 image AND the trailing checksum into M4 RAM.
    # Reserve that word and round UP to the actual 8-byte input alignment.
    # objcopy emits the section's first byte, not padding from MEMORY origin.
    # A misaligned origin made ld move .app up by 4 bytes while the header
    # retained the lower origin, shifting all instructions/pointers on load.
    m4_end = 0x10080000 + len(m4) + 4
    addr = (m4_end + 7) & ~7
    print(f"{app}: M4 end including checksum={m4_end:#x}, aligned M0 origin={addr:#x}", flush=True)
    directory = cbuild / "application/CMakeFiles/application.elf.dir/external" / app
    # CMake cross-compilation emits .obj, while some other generators emit .o.
    objs = []
    for stem in ("main.cpp", app + ".cpp"):
        matches = [directory / (stem + suffix) for suffix in (".obj", ".o")]
        matches = [p for p in matches if p.is_file()]
        require(len(matches) == 1, f"{app}: expected one object for {stem}; found {matches}; directory entries: {sorted(p.name for p in directory.glob('*'))}")
        objs.append(matches[0])
    shim = custom / "stock_compat" / (app + ".obj")
    require(shim.is_file(), f"{app}: missing compatibility object {shim}")
    objs.append(shim)
    print(f"{app}: linking {[str(p) for p in objs]}", flush=True)
    (work / (app + ".object-undefined.txt")).write_text(run("arm-none-eabi-nm", "-u", *objs))
    lds = work / (app+".ld")
    lds.write_text(f"""
MEMORY {{ appmem (rwx) : ORIGIN = {addr:#x}, LENGTH = 32K }}
SECTIONS {{
 .app : ALIGN(4) {{
   KEEP(*(.external_app.app_{app}.application_information))
   *(.text .text.* .gnu.linkonce.t.*)
   *(.rodata .rodata.* .gnu.linkonce.r.*)
   *(.data .data.* .sdata .sdata.* .gnu.linkonce.d.*)
   *(.bss .bss.* .sbss .sbss.* .gnu.linkonce.b.* COMMON)
   . = ALIGN(4); BYTE(0); . = ALIGN(4);
 }} > appmem
 .unexpected_init : {{
   KEEP(*(.preinit_array* .init_array* .fini_array* .ctors* .dtors*))
 }} > appmem
 ASSERT(SIZEOF(.unexpected_init) == 0, "App requires static constructors")
 /DISCARD/ : {{ *(.ARM.exidx* .ARM.extab* .eh_frame* .note.GNU-stack) }}
}}
""")
    elf = work / (app+".elf")
    binary = work / (app+".bin")
    log = run("arm-none-eabi-ld","--gc-sections","--no-undefined","--emit-relocs",
              "--just-symbols="+str(reference),"-T",lds,
              "-e","_application_information_"+app,
              "-Map="+str(work/(app+".map")),"-o",elf,*objs)
    print(log)
    sections = run("arm-none-eabi-readelf","-SW",elf)
    (work/(app+".sections.txt")).write_text(sections)
    match = re.search(r"^\s*\[\s*\d+\]\s+\.app\s+PROGBITS\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+.*?\s+(\d+)\s*$", sections, re.M)
    require(match is not None, app+": .app section missing")
    section_vma, section_size, section_align = int(match[1],16), int(match[2],16), int(match[3])
    require(section_vma == addr, f"{app}: ELF .app VMA {section_vma:#x} != loader address {addr:#x}")
    require(section_align > 0 and addr % section_align == 0, app+": incorrect section alignment")
    print(f"{app}: ELF VMA == loader address {addr:#x}; section alignment={section_align}", flush=True)
    for line in sections.splitlines():
        match = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+[0-9a-fA-F]+\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+\S+\s+(\S+)",line)
        if match:
            name,size,flags=match.groups()
            require(not ("A" in flags and int(size,16)>0 and name!=".app"), app+": unexpected allocated section "+name)
    relocs = run("arm-none-eabi-readelf","-rW",elf)
    (work/(app+".relocations.txt")).write_text(relocs)
    final = symbols(elf)
    header_symbol = "_application_information_" + app
    require(header_symbol in final and final[header_symbol][0] == section_vma, app+": application header is not the first byte of .app")
    # Reject every relocation against other external app regions, and verify all references
    # to imported global symbols have the original stock address and symbol type.
    in_app=False
    imported=set()
    for line in relocs.splitlines():
        if line.startswith("Relocation section"):
            in_app=bool(re.search(r"'\.rela?\.app'",line))
        if not in_app: continue
        f=line.split()
        if len(f)<5 or not f[2].startswith("R_ARM_"): continue
        val=int(f[3],16)
        name=f[4]
        require(not (0xADB00000 <= val < 0xAF000000), app+": cross-app relocation "+name)
        if name in stock_symbols and not (addr <= (val & ~1) < addr+32768):
            require((val & ~1)==(stock_symbols[name][0] & ~1),app+": imported address changed "+name)
            imported.add(name)
        elif not (addr <= (val & ~1) < addr+32768):
            # Allow local section references only if they are internal to the app.
            # All other references must resolve to a named original stock symbol.
            require(name in stock_symbols,app+": unknown external relocation "+name)
    require(imported,app+": no imported stock references checked")
    for name in imported:
        v,sz,typ,ndx=stock_symbols[name]
        require(not (0xADB00000 <= v < 0xAF000000),app+": external symbol "+name)
    (work/(app+".imports.txt")).write_text("\n".join(f"{stock_symbols[n][0]:08x} {n}" for n in sorted(imported))+"\n")
    require(not run("arm-none-eabi-nm","-u",elf).strip(), app+": unresolved symbols")
    run("arm-none-eabi-objcopy","-O","binary","--only-section=.app",elf,binary)
    data=bytearray(binary.read_bytes())
    require(84<=len(data)<=32768 and len(data)%4==0,app+": bad M0 size")
    require(len(data)==section_size, app+": objcopy size differs from ELF section")
    entry,hdr,version=struct.unpack_from("<III",data,4)
    require(hdr==3 and version==expected,app+": wrong header/version")
    require(entry&1 and addr <= (entry&~1)<addr+len(data),app+": bad entry")
    require(data[76:80]==tag,app+": wrong M4 tag")
    require(addr >= m4_end and addr + len(data) <= 0x10090000, app+": loaded app overlaps M4 or exceeds RAM")
    struct.pack_into("<I",data,0,addr)
    struct.pack_into("<I",data,80,len(data))
    data.extend(m4)
    data.extend(struct.pack("<I",(-sum(x[0] for x in struct.iter_unpack("<I",data)))&0xffffffff))
    require(sum(x[0] for x in struct.iter_unpack("<I",data))&0xffffffff==0,app+": checksum")
    (work/(app+".ppma")).write_bytes(data)
    print(f"PASS {app}: {len(data)} bytes, {len(imported)} imported stock symbols, entry={entry:#x}, version={version:#x}, SHA256={sha(data)}")
# Report all app link failures in a single build instead of stopping at the first one.
failures = []
for app, tag in apps.items():
    try:
        link_app(app, tag)
    except Exception as exc:
        detail = traceback.format_exc()
        (work / (app + ".error.txt")).write_text(detail)
        print(detail, flush=True)
        failures.append(f"{app}: {exc}")
require(not failures, "Link/validation failed:\n" + "\n".join(failures))
# Atomic release gate: do not publish a partial package.
appdir=output/"APPS"
appdir.mkdir()
for app in apps:
    (appdir/(app+".ppma")).write_bytes((work/(app+".ppma")).read_bytes())
print("ALL THREE STOCK APPS PASSED STATIC CHECKS. Hardware test still required.")
