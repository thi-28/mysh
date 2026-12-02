# mysh

A small Unix shell written in C11 using only POSIX APIs. Work in progress:
built stage by stage, see `docs/notes/`.

## Build

```sh
make          # build ./mysh
make test     # unit tests + end-to-end tests
make asan     # same tests under AddressSanitizer + UBSan
make clean
```
