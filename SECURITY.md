# Private inputs and device safety

Keep builds, credentials and captures outside the checkout. Never publish raw
FDTs, eFuse/devinfo, NVRAM, EEPROM, Wi-Fi profiles, keys, crash dumps, GPT,
partition images, account data, serials, or full diagnostic logs. Boot images
can embed per-unit data. Report a redacted excerpt, version and test profile.
If a secret was exposed, rotate it before cleaning Git history.

This project is a development kit. Review scripts before running as root.
Partition layout, slot selection, charger controls and display memory depend
on the SKU and firmware. Installation scripts can erase userdata or prevent
booting. Maintain verified backups and an independent recovery path. A path
such as /dev/sdc83 in an archived experiment is not a device selector.

Before sharing, review the staged diff and all commit authors, run REUSE lint
and Gitleaks on the full main history and both kernel deltas. Run a separate
scan of upstream snapshots. Linux includes intentional test keys, notably
tools/testing/selftests/sgx/sign_key.pem. Compare findings to the pinned
archive instead of suppressing whole directories. Never reuse sample keys.
