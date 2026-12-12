# Stock n_261211 app-only build

Target: HackRF Pro / PRALINE, official nightly-tag-2026-12-11, commit 5a2d755e436bfb364c1058334e7387ba322cc96a, VERSION_STRING=n_261211.

This branch retains all three migrated apps from dev/n261211-apps. That branch's normal build changes the M0 link layout; simply matching VERSION_MD5 is not sufficient. This workflow builds the unmodified upstream firmware separately and requires a byte-identical official reference. Each app's object files are then linked independently against the original reference ELF symbol addresses, not those of the custom M0 firmware. The app's own code and static data live in its assigned RAM and its original upstream M4 image is bundled. The 4-byte checksum guard prevents the bundled image checksum from overwriting the app header.

The workflow releases an APPS-only artifact only when all checks succeed. No firmware is packaged for flashing. No loader check is removed or bypassed. Static checks are not equivalent to device testing.

If the reference differs or an app cannot resolve against stock symbols, inspect the diagnostics; do not install an app from an unverified build. Existing official firmware and apps should be retained.
