# zstd 1.5.7, one file

`zstd.c` is upstream's own amalgamation of <https://github.com/facebook/zstd>
at tag `v1.5.7` (BSD licence, `LICENSE`), used by `common/ngmap`. Two changes:
`ZSTD_MULTITHREAD` is not defined, and `zstd.c`, `zstd.h` and `zstd_errors.h`
start by including `zstd_prefix.h`, which renames every external symbol so this
copy can live next to another zstd (a static libcurl brings one). To make
`zstd.c` again:

```bash
cd zstd/build/single_file_libs
sed -i.bak '/^#define ZSTD_MULTITHREAD$/d' zstd-in.c
python3 combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstd.c zstd-in.c
```

`zstd_prefix.h` holds one `#define <symbol> ngmap_<symbol>` for each name that
`nm -g --defined-only` lists for the object of the unchanged `zstd.c`. zstd redefines three of
them inside (`ZSTD_isError`, `FSE_isError`, `HUF_isError`), so `zstd.c` has a
`#undef` before that, and `ZSTD_isError`'s `#define` again after it.
