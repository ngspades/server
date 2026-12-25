# zstd 1.5.7, one file

`zstd.c` is upstream's own amalgamation of <https://github.com/facebook/zstd>
at tag `v1.5.7` (BSD licence, `LICENSE`), used by `common/ngmap`. The one change
is that `ZSTD_MULTITHREAD` is not defined. To make it again:

```bash
cd zstd/build/single_file_libs
sed -i.bak '/^#define ZSTD_MULTITHREAD$/d' zstd-in.c
python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstd.c zstd-in.c
```
