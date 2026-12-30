#!/bin/bash
set -e

IMAGE=build/kernel/img/os.img
MBR=build/boot/bin/first.bin
VBR=build/boot/bin/second.bin
KERNEL=build/kernel/bin/kernel.bin
TEST_PROC_DIR=build/test_processes/bin

mkdir -p "$(dirname "$IMAGE")"

echo "Creating disk image..."

# Initialize 1 MiB disk image
dd if=/dev/zero of="$IMAGE" bs=1M count=1 2>/dev/null

return_sectors(){
    local bytes=$(stat -c%s "$1") # Gets the size in bytes
    local sectors=$(( (bytes + 511) / 512 ))
    echo "$sectors"
}

# Calculate partition size
boot_partition_sectors=$(($(return_sectors "$KERNEL") + 1)) # account for the VBR

# Create MBR partition table
sfdisk "$IMAGE" <<EOF
label: dos
unit: sectors

start=1, size=$boot_partition_sectors, type=0xDA, bootable
EOF

# Write MBR boot code (preserve partition table)
dd if="$MBR" of="$IMAGE" bs=1 count=446 conv=notrunc 2>/dev/null

# Write VBR
dd if="$VBR" of="$IMAGE" bs=512 seek=1 conv=notrunc 2>/dev/null

# Write kernel
dd if="$KERNEL" of="$IMAGE" bs=512 seek=2 conv=notrunc 2>/dev/null

# Write test processes, can be of any size
proc_start=$((boot_partition_sectors + 1)) # 1 at the start for MBR
# keeping 100 for now since the kernel can't figure out yet
offset=0
for file in "$TEST_PROC_DIR"/*.bin; do
    dd if="$file" of="$IMAGE" bs=512 seek=$((100 + offset)) conv=notrunc 2>/dev/null
    ((offset += $(return_sectors "$file")))
done

echo "Disk image created."
