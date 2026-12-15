# Contributing

Record model, RAM, firmware version, kernel tree hash, overlay order and boot
mode. Include a minimal redacted observation, expected result, recovery method
and what remains untested. Separate Android observations from Linux results.
Keep experimental DT changes out of default profiles until hardware validation.

Make kernel changes on a topic branch in the [kernel fork](https://github.com/djpallax/linux-tb375fc) based on tb375fc-VERSION.
Export patches from vVERSION in commit order. Update the series list,
sources.tsv final tree, provenance and REUSE entries. Verify reconstruction
from the original archive. Keep patches and full sources synchronized.
Use the affected file's existing license, preserve credits and state the
source revision for backports. Review [private inputs](SECURITY.md).
