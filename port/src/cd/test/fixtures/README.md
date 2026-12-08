# .chd fixtures of the disc container test

`disc_containertest` (port/src/cd/test/containertest.c) reads these and compares
every track and sector with the synthetic cue sheet the test writes itself. They
hold no game data: the synthetic disc is a data track of 50 Mode 2 sectors and
two audio tracks, one with its pregap in the file (INDEX 00) and one with a
PREGAP that is not, in made-up bytes.

Each was made by chdman 0.276 (MAME's, in Debian's mame-tools package) from the
cue sheet and .bin that `disc_containertest --write-synthetic DIR` writes:

| File                 | Command                                                   | Codecs            |
|----------------------|-----------------------------------------------------------|-------------------|
| synthetic.chd        | `chdman createcd -i synthetic.cue -o synthetic.chd`        | cdlz, cdzl, cdfl  |
| synthetic-cdzs.chd   | `chdman createcd -c cdzs,cdfl -i synthetic.cue -o ...`     | cdzs, cdfl        |
| synthetic-zstd.chd   | `chdman createcd -c zstd -i synthetic.cue -o ...`          | zstd              |
| synthetic-zlib.chd   | `chdman createcd -c zlib -i synthetic.cue -o ...`          | zlib              |

The synthetic disc is the test's: change it there and make these again.
