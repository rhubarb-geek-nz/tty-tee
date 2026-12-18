# rhubarb-geek-nz/tty-tee
Run child process with pseudo-terminal and duplicate output on stdout and stderr

## Introduction
The purpose of this is to run an interactive program and capture the output to a file

Example running vi and capturing output

```
$ tty-tee vi file.txt 2>vi.log
```

## Build
Build with

### Linux

```
$ make CFLAGS="-Wall -Werror -D_XOPEN_SOURCE=600 -D_DEFAULT_SOURCE"
```

### BSD

```
$ make CFLAGS="-Wall -Werror -D__BSD_VISIBLE"
```

### macOS

```
$ make CFLAGS="-Wall -Werror -arch arm64 -arch x86_64"
```
