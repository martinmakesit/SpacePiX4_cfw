// Spool tag decoding: what's on the tag -> SpoolInfo. Plain C++, host-tested.
//
// Formats:
//   Bambu Lab    MIFARE Classic 1K, sectors keyed from the UID with
//                HKDF-SHA256 (Bambu-Research-Group/RFID-Tag-Guide).
//                Includes drying temperature and time.
//   OpenSpool    NTAG213/215/216, one NDEF MIME record "application/json"
//                {"protocol":"openspool","type":"PLA","color_hex":...}.
//                Also what paxx12's Snapmaker U1 firmware writes/reads.
//   Anything else (Creality, Snapmaker, Qidi, blank tags) is reported by
//   UID only. A UID can still be mapped to a preset later.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace spx {

enum class TagFormat : uint8_t { None, UidOnly, Bambu, OpenSpool };

const char* formatName(TagFormat f);

struct SpoolInfo {
  TagFormat format = TagFormat::None;
  uint8_t uidLen = 0;
  uint8_t uid[10] = {0};
  uint64_t spoolId = 0;      // identity used for slot assignment (see spoolIdentity)
  char material[17] = "";    // "PLA", "PETG", ...
  char variant[17] = "";     // "PLA Basic" (Bambu) or brand (OpenSpool)
  bool hasColor = false;
  uint8_t rgb[3] = {0, 0, 0};
  uint16_t weightG = 0;      // 0 = unknown
  int16_t dryTempC = -1;     // from the tag, else from the material table, else -1
  int16_t dryHours = -1;
  bool dryFromTag = false;   // true when the tag itself carried the drying values
  int16_t nozzleMinC = -1, nozzleMaxC = -1;
};

// ---- identity ---------------------------------------------------------------
uint64_t fnv1a64(const uint8_t* d, size_t n, uint64_t h = 0xcbf29ce484222325ULL);

// Bambu spools carry two tags (one per side) with the same "tray UID" in
// block 9, so the identity is that when known, else the tag UID. Two tags of
// one spool then count as one spool when sorting out which slot it's in.
void setUidIdentity(SpoolInfo& s);

// ---- Bambu -------------------------------------------------------------------
// The 16 sector A-keys (6 bytes each) for a tag UID (4 bytes on these tags).
void bambuKeys(const uint8_t* uid, size_t uidLen, uint8_t keys[16][6]);

// Blocks the decoder reads. Read them in this order; 1,2 are in sector 0,
// 4,5,6 in sector 1 and 9 in sector 2.
static const uint8_t kBambuBlocks[] = {1, 2, 4, 5, 6, 9};
constexpr size_t kBambuBlockCount = sizeof kBambuBlocks;

// blocks[i] holds block kBambuBlocks[i]. Returns false if it doesn't look
// like a Bambu tag (no "GF" material id, no filament type).
bool decodeBambu(const uint8_t blocks[kBambuBlockCount][16], SpoolInfo& s);

// ---- NDEF / OpenSpool --------------------------------------------------------
// mem is NFC Forum Type 2 user memory starting at page 4. Returns how many
// bytes of it are needed to hold the whole NDEF TLV, 0 if there is none,
// or -1 if more bytes are needed just to know (call again with more).
int ndefBytesNeeded(const uint8_t* mem, size_t n);

// Decodes an OpenSpool record from type 2 user memory.
bool decodeOpenSpool(const uint8_t* mem, size_t n, SpoolInfo& s);

// ---- drying presets ----------------------------------------------------------
// Fallback drying settings by material name (prefix match, case-insensitive).
// Edit the table in SpoolTag.cpp. Returns false if the material is unknown.
bool materialDryPreset(const char* material, int16_t& tempC, int16_t& hours);

}  // namespace spx
