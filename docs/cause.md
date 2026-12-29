# Why fseventsd runs away: the cleanup counter runs out

`fseventsd` keeps recent file events in a table and sweeps out the ones nobody needs any more. The sweep has a 32-bit cursor that only grows. After 8,388,607 passes it stops, and only a restart of the daemon or a larger table sets it going again. Once the table is at its largest size, released events are never freed, and memory and CPU use climb until somebody restarts the daemon.

I did not find this first. Credit goes to the author of Apple Developer Forums thread [849819](https://developer.apple.com/forums/thread/849819) (October 2026, macOS 26.7.1, FB25090184), rossc719, who also read the cursor on a live Mac, and to the author of FB25224901, who found the same code in 15.7.9. This page is what I checked on my own Mac and in a VM.

## In the code

`fseventsd` arm64e, UUID `653F7298-3DBA-3FBC-80FF-301518BB587F`: the same file in macOS 27.3 (26C62) and 27.3.1 (26C91). Static addresses:

| Address | What it does |
|---|---|
| `0x1000046a8` to `0x1000046b0` | loads the cursor; above `0xfffffdff` the sweep returns without cleaning anything |
| `0x1000046b4` | otherwise scans the next 512 buckets, and the cursor moves on by 512 |
| `0x1000059c0` | a table resize sets the cursor back to zero |
| `0x10000595c` | the size limit: 262,144 buckets is the last one, then `event table has grown too large` |

`0xfffffe00 / 512 = 8,388,607` passes. A fresh table has 4,096 buckets and doubles at 75 % full, six times at most. So a daemon has at most seven rounds of 8,388,607 passes. A busy moment can double the table early, and then it has fewer.

This is also why a rise sometimes clears by itself: the cursor stops while the table can still grow, the backlog fills the table, the table doubles, and the sweep starts again. At the largest size there is no next time. It is not always that gentle before: rossc719 reported a runaway on 20 October, with high CPU and late notifications, while two doublings were still available.

## Test 1: the cursor is the cause

A VM with macOS 27.3, the same daemon, SIP off. The table was at 262,144 buckets, and the load was the same in the first two rows: 150,000 new files in 30 seconds. After the reset only 1,500 more files followed.

| State of the sweep | Footprint after the load |
|---|---|
| working | 8.2 MB |
| cursor set to its limit in memory | 83.5 MB; 307,198 of 310,131 records had no references |
| cursor set back to zero, no restart | 9.8 MB, 15 seconds later |

Only that one number changed between the runs.

## Test 2: it happens by itself

The same VM. Nothing was written to the daemon; the cursor was only read, every 5 seconds. The load ran in five-minute rounds: the same 500 files re-opened as fast as possible, then 10,000 new files. In one night the sweep stopped four times, each time at exactly 8,388,607 passes, with the table at 8,192, 16,384, 32,768 and 65,536 buckets. After the first three stops, new files filled the table until it doubled, and the sweep resumed. After the fourth the VM's disk was full and the load ended; in the next four hours nothing was reclaimed.

The run did not reach the largest table. That last step is test 1, what rossc719 saw on a live Mac on 6 October (cursor at its limit, largest table, 26.6 MB to 2.31 GB in about six minutes), and this line from my Mac's own log at the start of the 6 December runaway:

```
2026-12-06 05:34:30.620 E  fseventsd[558:131f] [com.apple.fsevents:daemon] event table has grown too large. (filled 196608 / mask 0x3ffff)
```

`mask 0x3ffff` is the 262,144-bucket table.

To repeat it: [`repro/README.md`](../repro/README.md).

## How wear shows from outside

The cursor cannot be read on a normal Mac, because SIP protects the process. The daemon's context switches can, without sudo:

```sh
top -l 1 -pid "$(pgrep -x fseventsd)" -stats pid,csw,mem
```

On my Mac one pass took about 2.6 context switches in one two-minute trace, so seven rounds are about 150 million. The three runaways here came at roughly 120 to 164 million. Those figures are reconstructed from event logs, not measured. In the VM the ratio ranged from 2 to more than 40, depending on the load, so treat the number as an odometer and not as a law.

What wears the daemon out is the number of passes, not the number of files: a steady trickle of single events costs far more passes than the same events in bursts. That is why test suites and builds matter, and why the onset does not follow the event rate. The number of watchers hardly matters: at 10, 100 and 1,000 files a second, 5 and 15 of them cost the same number of passes, within 7 %.

## Seen on the way: read buffers are not returned

In test 2 the daemon also fell behind the load for about an hour and forty minutes, and its footprint rose to 6.4 GB while the sweep was still working. That was not the event table: `heap` showed 43,213 blocks of 256 KB, which look like read buffers. Four hours after the load ended they were still there. The load was extreme, and I have not seen this on my Mac.

## Reported to Apple

FB25046068, with both tests, on 29 December 2026. Others: FB25090184, FB25224901, FB25346707, FB25982550. In the forum thread an Apple engineer wrote "there are definitely bugs here"; he did not confirm this cause and named no release with a fix. The release notes for 27.2, 27.3 and the 27.4 beta do not mention it.
