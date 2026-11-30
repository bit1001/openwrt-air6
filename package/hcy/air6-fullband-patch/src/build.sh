#!/bin/sh
set -eu
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$DIR"
mkdir -p .stubs

cat > .stubs/libc_stub.c << 'EOF'
void printf(void){} void snprintf(void){} void strcmp(void){} void memcmp(void){}
void memcpy(void){} void memset(void){} void strtoul(void){} void fopen(void){}
void fread(void){} void fwrite(void){} void fclose(void){} void usleep(void){}
void alarm(void){} void popen(void){} void pclose(void){} void mkdir(void){}
void strstr(void){} void __libc_start_main(void){}
EOF

cat > .stubs/libccci_stub.c << 'EOF'
void ccci_ccb_register(void){} void ccci_ccb_unregister(void){}
void ccci_ccb_get_config(void){} void ccci_ccb_write_alloc(void){}
void ccci_ccb_write_done(void){} void ccci_ccb_read_get(void){}
void ccci_ccb_read_done(void){}
EOF

CLANG="${CLANG:-}"
if [ -z "$CLANG" ]; then
    if [ -x /usr/bin/clang ]; then CLANG=/usr/bin/clang; else CLANG=clang; fi
fi
LLD="${LLD:-}"
if [ -z "$LLD" ]; then
    if [ -x /opt/homebrew/bin/ld.lld ]; then LLD=/opt/homebrew/bin/ld.lld; else LLD=ld.lld; fi
fi

"$CLANG" --target=aarch64-linux-musl -fPIC -ffreestanding -nostdlib -O2 -c .stubs/libc_stub.c -o .stubs/libc_stub.o
"$LLD" -shared -soname libc.so .stubs/libc_stub.o -o .stubs/libc.so

"$CLANG" --target=aarch64-linux-musl -fPIC -ffreestanding -nostdlib -O2 -c .stubs/libccci_stub.c -o .stubs/libccci_stub.o
"$LLD" -shared -soname libccci.so .stubs/libccci_stub.o -o .stubs/libccci.so

"$CLANG" --target=aarch64-linux-musl -mgeneral-regs-only -ffreestanding -fno-builtin -fno-stack-protector -ffunction-sections -fdata-sections -O2 -Wall -Wextra -Werror \
    -c n41_runner.c -o .stubs/n41_runner.o

"$LLD" \
    -dynamic-linker /lib/ld-musl-aarch64.so.1 \
    --enable-new-dtags -rpath /usr/lib/air6-fullband:/lib:/usr/lib \
    -s --gc-sections --build-id=none \
    -e _start \
    .stubs/n41_runner.o .stubs/libc.so .stubs/libccci.so \
    -o n41_native_runner.stripped

rm -rf .stubs
chmod 0755 n41_native_runner.stripped
cp -f n41_native_runner.stripped n41_native_runner
echo "Built: $DIR/n41_native_runner.stripped ($(wc -c < n41_native_runner.stripped) bytes)"
file n41_native_runner.stripped
