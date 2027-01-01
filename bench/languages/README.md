# The same hot loops in Blood, Rust and C++

Three loops that a drawing program spends its time in (a blur, the difference of
two tiles, filling polygons), written the same way in each language, to decide
with numbers what WiderPro should be written in.

`BLOOD=<folder of a Blood release> ./build.sh && ./run.sh` builds every variant,
checks that all give the same bytes, and prints the times.

Result with Blood 0.0.30 on 2027-01-01 ([report](REPORT-blood-0.0.30.md)): on the
same processor level it was 10 to 13 % slower than our Rust, built two to three
times slower, and made no library for Windows that we could use. Measure again
when it has a first stable version and Windows is no longer experimental.
