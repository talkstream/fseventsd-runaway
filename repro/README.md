# Reproduce it in a VM

**Use a throwaway macOS VM, not your Mac.** `tab` needs SIP switched off, and its `set` command writes into a running system daemon. Read [the cause](../docs/cause.md) first.

- `gen.c` makes file events: `gen <dir> <per second, 0 = flat out> <seconds> [number of files to reuse]`.
- `tab.c` reads the event table of `fseventsd`: `tab <offset> read`, `walk`, `sample <seconds> <ms>` or `set <cursor>`. The offset belongs to one build of the daemon. For UUID `653F7298-3DBA-3FBC-80FF-301518BB587F` (macOS 27.3 and 27.3.1, arm64e) it is `26830`. On any other build that number points at something else.

```sh
cc -O2 -o gen gen.c
cc -O2 -framework CoreServices -o tab tab.c
dwarfdump --uuid /System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/FSEvents.framework/Versions/A/Support/fseventsd
```

**Wait for it (test 2).** Loop these two and watch `cursor` and `filled`. In a VM on an M3 Pro each stop took from half an hour to three hours. Delete `/tmp/same` now and then: a full disk ended my run.

```sh
mkdir -p /tmp/same
./gen /tmp/same 0 285 500
./gen /tmp/same 1000 10
sudo ./tab 26830 read
```

The first `gen` re-opens the same 500 files flat out, the second makes 10,000 new ones. The sweep has stopped when `cursor / 512` is 8388607.

**Or skip the wait (test 1).** It needs the largest table, 262,144 buckets. A fresh `fseventsd` starts at 4,096, and each stop doubles the table once, so grow it first. The loop ends by itself:

```sh
mkdir -p /tmp/same
while sudo ./tab 26830 read 2>/dev/null | grep '"buckets"' | grep -qv '"buckets":262144,'; do
  sudo ./tab 26830 set 0xfffffe00 >/dev/null
  ./gen /tmp/same 0 3
done
```

Then stop the cleanup, add 150,000 files, look, and set the counter back:

```sh
sudo ./tab 26830 set 0xfffffe00
./gen /tmp/same 5000 30
sudo ./tab 26830 walk
sudo ./tab 26830 set 0
./gen /tmp/same 100 15
sudo ./tab 26830 walk
```

The first `walk` shows `unreferenced` records that stay in the table. After `set 0` and a few events, which make the sweep run more often, the second shows them gone.
