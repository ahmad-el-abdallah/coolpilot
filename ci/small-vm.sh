#!/bin/bash
# Runs a script as root in a small virtual machine, booted from this computer's own kernel. The disk proofs of wipe/ and
# recover/ need real filesystems on a disk; this gives them one without root and without touching a real drive.
#
#   small-vm.sh <folder> <script in it> <disk image>...
#
# The folder is /app inside and /usr is this computer's, both read-only. The images are /dev/sda, /dev/sdb, ...: 5400 rpm
# hard disks without TRIM, as far as the machine can tell. ONLY is passed on. Needs qemu-system-x86_64 (or QEMU=<path>).
set -euo pipefail

app="$(cd "$1" && pwd)" script="$2"
shift 2
qemu="${QEMU:-qemu-system-x86_64}"
command -v "$qemu" >/dev/null || { echo "This needs qemu-system-x86_64" >&2; exit 1; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
kernel="/usr/lib/modules/$(uname -r)"

# Just enough to mount /usr, copied from this computer with its libraries.
mkdir -p "$work/initrd"/{bin,dev,proc,sys,new,modules}
for tool in bash mount insmod mkdir ln chroot sleep; do
  cp -L "$(command -v "$tool")" "$work/initrd/bin/$tool"
  ldd "$(command -v "$tool")" | grep -o '/[^ ]*' | while read -r library; do
    mkdir -p "$work/initrd$(dirname "$library")"
    cp -L "$library" "$work/initrd$library"
  done
done
modules=()
while read -r verb file _; do
  [[ $verb == insmod ]] || continue
  name="$(basename "${file%.zst}")"
  [[ -e "$work/initrd/modules/$name" ]] && continue
  if [[ $file == *.zst ]]; then zstd -qdc "$file" >"$work/initrd/modules/$name"; else cp "$file" "$work/initrd/modules/$name"; fi
  modules+=("$name")
done < <(for module in virtio_pci 9pnet_virtio 9p; do modprobe -S "$(uname -r)" --show-depends "$module"; done)

{
  echo '#!/bin/bash'
  echo 'export PATH=/bin LD_LIBRARY_PATH=/usr/lib:/lib64'
  echo 'mount -t proc proc /proc; mount -t sysfs sys /sys'
  for name in "${modules[@]}"; do echo "insmod /modules/$name"; done
  cat <<'INIT'
mount -t tmpfs tmpfs /new
mkdir -p /new/usr /new/app /new/proc /new/sys /new/dev /new/run /new/tmp /new/etc /new/proof
mount -t 9p -o trans=virtio,version=9p2000.L,ro,msize=262144 usr /new/usr
mount -t 9p -o trans=virtio,version=9p2000.L,ro,msize=262144 app /new/app
for l in bin lib lib64 sbin; do ln -s usr/$l /new/$l; done
mount -t proc proc /new/proc; mount -t sysfs sys /new/sys; mount -t devtmpfs dev /new/dev
echo 'root:x:0:0::/:/bin/bash' >/new/etc/passwd
INIT
  echo "LD_LIBRARY_PATH= chroot /new /bin/bash /app/$script --inside"
  echo 'echo o >/proc/sysrq-trigger'
  echo 'sleep 60'
} >"$work/initrd/init"
chmod +x "$work/initrd/init"
(cd "$work/initrd" && find . | cpio --quiet -o -H newc) >"$work/initrd.img"

disks=(-device "ahci,id=ahci")
n=0
for image in "$@"; do
  disks+=(-drive "if=none,id=disk$n,format=raw,file=$image,discard=unmap,detect-zeroes=unmap"
    -device "ide-hd,bus=ahci.$n,drive=disk$n,rotation_rate=5400,discard_granularity=0")
  n=$((n + 1))
done
accelerate=(); [[ -w /dev/kvm ]] && accelerate=(-enable-kvm -cpu host)
"$qemu" "${accelerate[@]}" -m 2048 -smp 2 -nodefaults -no-reboot -display none -serial stdio \
  -kernel "$kernel/vmlinuz" -initrd "$work/initrd.img" -append "console=ttyS0 quiet loglevel=3 panic=-1 only=${ONLY:-}" \
  "${disks[@]}" \
  -virtfs local,path=/usr,mount_tag=usr,security_model=none,readonly=on \
  -virtfs "local,path=$app,mount_tag=app,security_model=none,readonly=on" </dev/null | tee "$work/log"
grep -q "^ALL AS EXPECTED" "$work/log"
