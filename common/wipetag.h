#pragma once

// What CoolPilot's wipes stamp at the start of every 4 KiB of the file offset they write, so a
// scan of a deleted file can tell "overwritten by CoolPilot" from contents that are still there:
// random data alone looks like any other file. 16 bytes of text, and its complement.
// The price: anyone who looks can see that the drive was wiped.
constexpr char WIPE_TAG_TEXT[9] = "COOLWIPE";
constexpr int WIPE_TAG_BLOCK = 4096;
constexpr int WIPE_TAG_SIZE = 16;
inline bool hasWipeTag(const char *bytes) {
    for (int i = 0; i < 8; ++i)
        if (bytes[i] != WIPE_TAG_TEXT[i] || char(~bytes[8 + i]) != WIPE_TAG_TEXT[i]) return false;
    return true;
}
