// Host tests for the portable RFID code: hashing/key derivation, PN532
// frames, tag decoders and slot assignment.  make -C tests rfid
#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "../SpacePiMITM/src/rfid/Pn532Frame.h"
#include "../SpacePiMITM/src/rfid/Sha256.h"
#include "../SpacePiMITM/src/rfid/SlotResolver.h"
#include "../SpacePiMITM/src/rfid/SpoolTag.h"

using namespace spx;

static int failures = 0;
#define CHECK(c)                                                  \
  do {                                                            \
    if (!(c)) {                                                   \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);         \
      ++failures;                                                 \
    }                                                             \
  } while (0)

static bool eqHex(const uint8_t* d, size_t n, const char* hex) {
  char buf[512];
  for (size_t i = 0; i < n; ++i) snprintf(buf + 2 * i, 3, "%02x", d[i]);
  return strcmp(buf, hex) == 0;
}

static void testSha() {
  uint8_t out[32];
  Sha256 s;
  s.update((const uint8_t*)"abc", 3);
  s.finish(out);
  CHECK(eqHex(out, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

  // RFC 5869 test case 1
  uint8_t ikm[22], salt[13], info[10], okm[42];
  memset(ikm, 0x0b, sizeof ikm);
  for (int i = 0; i < 13; ++i) salt[i] = (uint8_t)i;
  for (int i = 0; i < 10; ++i) info[i] = (uint8_t)(0xf0 + i);
  hkdfSha256(salt, sizeof salt, ikm, sizeof ikm, info, sizeof info, okm, sizeof okm);
  CHECK(eqHex(okm, 42, "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865"));
}

static void testBambuKeys() {
  // Reference values from Python hmac/hashlib HKDF with the guide's
  // parameters (salt = master, ikm = UID, info = "RFID-A\0").
  const uint8_t uid[4] = {0x75, 0x88, 0x6B, 0x1D};
  uint8_t keys[16][6];
  bambuKeys(uid, 4, keys);
  CHECK(eqHex(keys[0], 6, "6e5b0ec6ef7c"));
  CHECK(eqHex(keys[1], 6, "4ce96076285f"));
  CHECK(eqHex(keys[15], 6, "d9805eec7045"));
}

static void testPn532Frames() {
  uint8_t f[pn532::kMaxFrame];
  size_t n = pn532::buildCommand(pn532::kGetFirmwareVersion, nullptr, 0, f, sizeof f);
  CHECK(n == 9 && eqHex(f, n, "0000ff02fed4022a00"));

  const uint8_t ack[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  CHECK(pn532::isAck(ack, 6));

  const uint8_t fw[] = {0x00, 0x00, 0xFF, 0x06, 0xFA, 0xD5, 0x03, 0x32, 0x01, 0x06, 0x07, 0xE8, 0x00};
  const uint8_t* d;
  size_t dn;
  CHECK(pn532::parseResponse(fw, sizeof fw, pn532::kGetFirmwareVersion, &d, &dn) == pn532::ParseResult::Ok);
  CHECK(dn == 4 && d[0] == 0x32 && d[1] == 0x01);
  uint8_t bad[sizeof fw];
  memcpy(bad, fw, sizeof fw);
  bad[9] ^= 1;
  CHECK(pn532::parseResponse(bad, sizeof bad, pn532::kGetFirmwareVersion, &d, &dn) ==
        pn532::ParseResult::BadChecksum);
  CHECK(pn532::parseResponse(fw, sizeof fw, pn532::kInListPassiveTarget, &d, &dn) ==
        pn532::ParseResult::WrongCommand);

  // Two targets: MIFARE Classic 1K (4-byte UID) + NTAG (7-byte UID).
  const uint8_t list[] = {0x02, 0x01, 0x00, 0x04, 0x08, 0x04, 0xDE, 0xAD, 0xBE, 0xEF,
                          0x02, 0x00, 0x44, 0x00, 0x07, 0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
  pn532::TargetA t[2];
  CHECK(pn532::parseTargetsA(list, sizeof list, t, 2) == 2);
  CHECK(t[0].tg == 1 && t[0].selRes == 0x08 && t[0].uidLen == 4 && t[0].uid[3] == 0xEF);
  CHECK(t[1].tg == 2 && t[1].selRes == 0x00 && t[1].uidLen == 7 && t[1].uid[6] == 0x66);
  CHECK(pn532::parseTargetsA(list, 8, t, 2) == -1);
}

static void testBambuDecode() {
  uint8_t b[kBambuBlockCount][16] = {};
  memcpy(b[0], "A00-K0  GFA00   ", 16);
  memcpy(b[1], "PLA", 3);
  memcpy(b[2], "PLA Basic", 9);
  const uint8_t b5[] = {0x00, 0xAE, 0x42, 0xFF, 0xE8, 0x03};
  memcpy(b[3], b5, sizeof b5);
  const uint8_t b6[] = {55, 0, 8, 0, 1, 0, 55, 0, 0xE6, 0x00, 0xBE, 0x00};  // 55C 8h, nozzle 190..230
  memcpy(b[4], b6, sizeof b6);
  memcpy(b[5], "0123456789ABCDEF", 16);
  SpoolInfo s;
  s.uidLen = 4;
  CHECK(decodeBambu(b, s));
  CHECK(s.format == TagFormat::Bambu);
  CHECK(!strcmp(s.material, "PLA") && !strcmp(s.variant, "PLA Basic"));
  CHECK(s.hasColor && s.rgb[1] == 0xAE && s.rgb[2] == 0x42);
  CHECK(s.weightG == 1000);
  CHECK(s.dryTempC == 55 && s.dryHours == 8 && s.dryFromTag);
  CHECK(s.nozzleMinC == 190 && s.nozzleMaxC == 230);

  // The spool's other tag: different UID, same tray UID -> same identity.
  SpoolInfo s2;
  s2.uidLen = 4;
  s2.uid[0] = 0x99;
  CHECK(decodeBambu(b, s2));
  CHECK(s2.spoolId == s.spoolId);

  b[0][8] = 'X';
  SpoolInfo s3;
  CHECK(!decodeBambu(b, s3));
}

// Wraps a JSON payload in an NDEF MIME record inside a type 2 TLV.
static size_t makeOpenSpool(const char* json, uint8_t* mem, size_t cap) {
  static const char kMime[] = "application/json";
  size_t jl = strlen(json), tl = sizeof kMime - 1;
  size_t rec = 3 + tl + jl;  // header, type len, payload len (SR)
  size_t w = 0;
  memset(mem, 0, cap);
  mem[w++] = 0x01;  // lock control TLV, skipped by the parser
  mem[w++] = 0x03;
  mem[w++] = 0xA0;
  mem[w++] = 0x10;
  mem[w++] = 0x44;
  mem[w++] = 0x03;
  if (rec < 0xFF) {
    mem[w++] = (uint8_t)rec;
  } else {
    mem[w++] = 0xFF;
    mem[w++] = (uint8_t)(rec >> 8);
    mem[w++] = (uint8_t)rec;
  }
  mem[w++] = 0xD2;  // MB ME SR, TNF=2
  mem[w++] = (uint8_t)tl;
  mem[w++] = (uint8_t)jl;
  memcpy(mem + w, kMime, tl);
  w += tl;
  memcpy(mem + w, json, jl);
  w += jl;
  mem[w++] = 0xFE;
  return w;
}

static void testOpenSpool() {
  uint8_t mem[512];
  const char* json =
      "{\"protocol\":\"openspool\",\"version\":\"1.0\",\"type\":\"PETG\",\"color_hex\":\"#FFAA10\","
      "\"brand\":\"Generic\",\"min_temp\":\"220\",\"max_temp\":250}";
  size_t n = makeOpenSpool(json, mem, sizeof mem);
  CHECK(ndefBytesNeeded(mem, 4) == -1);
  CHECK(ndefBytesNeeded(mem, n) == (int)n - 1);
  SpoolInfo s;
  s.uidLen = 7;
  s.uid[0] = 0x04;
  CHECK(decodeOpenSpool(mem, n, s));
  CHECK(s.format == TagFormat::OpenSpool);
  CHECK(!strcmp(s.material, "PETG") && !strcmp(s.variant, "Generic"));
  CHECK(s.hasColor && s.rgb[0] == 0xFF && s.rgb[1] == 0xAA && s.rgb[2] == 0x10);
  CHECK(s.nozzleMinC == 220 && s.nozzleMaxC == 250);
  CHECK(s.dryTempC == 65 && !s.dryFromTag);  // from the material table
  CHECK(s.spoolId != 0);

  SpoolInfo o;
  n = makeOpenSpool("{\"protocol\":\"tigertag\"}", mem, sizeof mem);
  CHECK(!decodeOpenSpool(mem, n, o));

  memset(mem, 0, sizeof mem);
  mem[0] = 0xFE;
  CHECK(ndefBytesNeeded(mem, 16) == 0);
}

static void testPresets() {
  int16_t t = 0, h = 0;
  CHECK(materialDryPreset("pla+", t, h) && t == 50);
  CHECK(materialDryPreset("PETG-CF", t, h) && t == 65);
  CHECK(materialDryPreset("PA6-CF", t, h) && t == 85);
  CHECK(materialDryPreset("PCTG", t, h) && t == 65);
  CHECK(!materialDryPreset("WOOD", t, h));
}

using R4 = SlotResolver<4>;

static void run(R4& r, std::initializer_list<std::initializer_list<uint64_t>> seen, int times = 1) {
  R4::Seen s[4];
  int i = 0;
  for (auto& row : seen) {
    for (uint64_t id : row) s[i].id[s[i].n++] = id;
    ++i;
  }
  for (int k = 0; k < times; ++k) r.update(s);
}

static void testResolver() {
  {  // Clean reads; confirm after 2 cycles.
    R4 r(2, 3);
    run(r, {{1}, {2}, {3}, {4}});
    CHECK(r.slot(0).id == 0);
    run(r, {{1}, {2}, {3}, {4}});
    CHECK(r.slot(0).id == 1 && r.slot(1).id == 2 && r.slot(2).id == 3 && r.slot(3).id == 4);
  }
  {  // Middle readers also see the left neighbour (two-sided Bambu spools).
    R4 r(1, 3);
    run(r, {{1}, {1, 2}, {2, 3}, {3, 4}});
    CHECK(r.slot(0).id == 1 && r.slot(1).id == 2 && r.slot(2).id == 3 && r.slot(3).id == 4);
    // Same picture, reader order reversed in each list.
    R4 r2(1, 3);
    run(r2, {{1}, {2, 1}, {3, 2}, {4, 3}});
    CHECK(r2.slot(1).id == 2 && r2.slot(2).id == 3);
  }
  {  // Slot 2's spool has no tag; reader 2 only sees slot 1's spool.
    R4 r(1, 3);
    run(r, {{1}, {1}, {3}, {4}});
    CHECK(r.slot(0).conflict && r.slot(1).conflict);  // a real tie, no guessing
    CHECK(r.slot(0).id == 0 && r.slot(1).id == 0);
    // Once slot 1 is known, the tie resolves to it.
    R4 r2(1, 3);
    run(r2, {{1}, {}, {3}, {4}});
    run(r2, {{1}, {1}, {3}, {4}});
    CHECK(r2.slot(0).id == 1 && !r2.slot(0).conflict);
    CHECK(r2.slot(1).id == 0);
  }
  {  // Brief dropouts don't empty a slot; a removed spool clears after 3 misses.
    R4 r(1, 3);
    run(r, {{1}, {2}, {}, {}});
    run(r, {{1}, {}, {}, {}}, 2);
    CHECK(r.slot(1).id == 2);
    run(r, {{1}, {}, {}, {}});
    CHECK(r.slot(1).id == 0);
  }
  {  // Swapping a spool needs confirmation.
    R4 r(2, 3);
    run(r, {{1}, {}, {}, {}}, 2);
    run(r, {{9}, {}, {}, {}});
    CHECK(r.slot(0).id == 1);
    run(r, {{9}, {}, {}, {}});
    CHECK(r.slot(0).id == 9);
  }
}

int main() {
  testSha();
  testBambuKeys();
  testPn532Frames();
  testBambuDecode();
  testOpenSpool();
  testPresets();
  testResolver();
  if (failures) {
    printf("%d failure(s)\n", failures);
    return 1;
  }
  printf("rfid tests passed\n");
  return 0;
}
