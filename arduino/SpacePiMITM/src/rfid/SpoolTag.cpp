#include "SpoolTag.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "Sha256.h"

namespace spx {

const char* formatName(TagFormat f) {
  switch (f) {
    case TagFormat::UidOnly: return "uid";
    case TagFormat::Bambu: return "bambu";
    case TagFormat::OpenSpool: return "openspool";
    default: return "none";
  }
}

uint64_t fnv1a64(const uint8_t* d, size_t n, uint64_t h) {
  for (size_t i = 0; i < n; ++i) {
    h ^= d[i];
    h *= 0x100000001b3ULL;
  }
  return h;
}

void setUidIdentity(SpoolInfo& s) { s.spoolId = fnv1a64(s.uid, s.uidLen); }

// Copies a fixed-width, NUL/space padded ASCII field.
static void copyField(char* dst, size_t cap, const uint8_t* src, size_t n) {
  size_t w = 0;
  for (size_t i = 0; i < n && w + 1 < cap; ++i) {
    char c = (char)src[i];
    if (!c) break;
    dst[w++] = (c >= 32 && c < 127) ? c : '?';
  }
  while (w && dst[w - 1] == ' ') --w;
  dst[w] = 0;
}

static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

// ---- Bambu -------------------------------------------------------------------

void bambuKeys(const uint8_t* uid, size_t uidLen, uint8_t keys[16][6]) {
  static const uint8_t salt[16] = {0x9a, 0x75, 0x9c, 0xf2, 0xc4, 0xf7, 0xca, 0xff,
                                   0x22, 0x2c, 0xb9, 0x76, 0x9b, 0x41, 0xbc, 0x96};
  static const uint8_t info[] = {'R', 'F', 'I', 'D', '-', 'A', 0};
  hkdfSha256(salt, sizeof salt, uid, uidLen, info, sizeof info, &keys[0][0], 16 * 6);
}

bool decodeBambu(const uint8_t b[kBambuBlockCount][16], SpoolInfo& s) {
  const uint8_t* b1 = b[0];
  const uint8_t* b2 = b[1];
  const uint8_t* b4 = b[2];
  const uint8_t* b5 = b[3];
  const uint8_t* b6 = b[4];
  const uint8_t* b9 = b[5];
  if (b1[8] != 'G' || !b2[0]) return false;  // material id "GFxxx", filament type present

  s.format = TagFormat::Bambu;
  copyField(s.material, sizeof s.material, b2, 16);
  copyField(s.variant, sizeof s.variant, b4, 16);
  s.rgb[0] = b5[0];
  s.rgb[1] = b5[1];
  s.rgb[2] = b5[2];
  s.hasColor = true;
  s.weightG = le16(b5 + 4);

  uint16_t dt = le16(b6), dh = le16(b6 + 2);
  if (dt >= 30 && dt <= 120 && dh >= 1 && dh <= 48) {
    s.dryTempC = (int16_t)dt;
    s.dryHours = (int16_t)dh;
    s.dryFromTag = true;
  } else {
    materialDryPreset(s.material, s.dryTempC, s.dryHours);
  }
  s.nozzleMaxC = (int16_t)le16(b6 + 8);
  s.nozzleMinC = (int16_t)le16(b6 + 10);

  bool trayUid = false;
  for (int i = 0; i < 16; ++i) trayUid |= b9[i] != 0;
  s.spoolId = trayUid ? fnv1a64(b9, 16) : fnv1a64(s.uid, s.uidLen);
  return true;
}

// ---- NDEF / OpenSpool --------------------------------------------------------

// Finds the NDEF TLV (type 0x03). Sets *start/*len to its value.
// Returns 1 found, 0 none, -1 need more bytes.
static int findNdefTlv(const uint8_t* m, size_t n, size_t* start, size_t* len) {
  size_t i = 0;
  while (i < n) {
    uint8_t t = m[i];
    if (t == 0x00) {  // NULL TLV
      ++i;
      continue;
    }
    if (t == 0xFE) return 0;  // terminator
    if (i + 1 >= n) return -1;
    size_t l, hdr;
    if (m[i + 1] == 0xFF) {
      if (i + 3 >= n) return -1;
      l = (size_t)m[i + 2] << 8 | m[i + 3];
      hdr = 4;
    } else {
      l = m[i + 1];
      hdr = 2;
    }
    if (t == 0x03) {
      *start = i + hdr;
      *len = l;
      return 1;
    }
    i += hdr + l;  // skip lock/memory-control TLVs
  }
  return -1;
}

int ndefBytesNeeded(const uint8_t* mem, size_t n) {
  size_t st, l;
  int r = findNdefTlv(mem, n, &st, &l);
  if (r <= 0) return r;
  return (int)(st + l);
}

// Minimal JSON lookup: the value of "key" as text (strings unquoted).
// Good enough for OpenSpool's flat object; not a general parser.
static bool jsonValue(const char* j, size_t n, const char* key, char* out, size_t cap) {
  size_t kl = strlen(key);
  for (size_t i = 0; i + kl + 2 < n; ++i) {
    if (j[i] != '"' || strncmp(j + i + 1, key, kl) != 0 || j[i + 1 + kl] != '"') continue;
    size_t p = i + kl + 2;
    while (p < n && (j[p] == ' ' || j[p] == ':' || j[p] == '\t' || j[p] == '\r' || j[p] == '\n')) ++p;
    if (p >= n) return false;
    size_t w = 0;
    if (j[p] == '"') {
      for (++p; p < n && j[p] != '"' && w + 1 < cap; ++p) out[w++] = j[p];
    } else {
      for (; p < n && j[p] != ',' && j[p] != '}' && j[p] != ' ' && w + 1 < cap; ++p) out[w++] = j[p];
    }
    out[w] = 0;
    return true;
  }
  return false;
}

static int hexNib(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = (char)tolower((unsigned char)c);
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool decodeOpenSpool(const uint8_t* mem, size_t n, SpoolInfo& s) {
  size_t st, l;
  if (findNdefTlv(mem, n, &st, &l) != 1 || st + l > n) return false;
  const uint8_t* p = mem + st;
  const uint8_t* end = p + l;
  // Walk the NDEF records looking for MIME application/json.
  while (p < end) {
    uint8_t h = *p++;
    bool sr = h & 0x10, il = h & 0x08;
    uint8_t tnf = h & 0x07;
    if (p >= end) return false;
    uint8_t typeLen = *p++;
    uint32_t payLen;
    if (sr) {
      if (p >= end) return false;
      payLen = *p++;
    } else {
      if (p + 4 > end) return false;
      payLen = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
      p += 4;
    }
    uint8_t idLen = 0;
    if (il) {
      if (p >= end) return false;
      idLen = *p++;
    }
    if ((size_t)(end - p) < (size_t)typeLen + idLen + payLen) return false;
    const char* type = (const char*)p;
    const char* pay = (const char*)p + typeLen + idLen;
    static const char kMime[] = "application/json";
    if (tnf == 0x02 && typeLen == sizeof kMime - 1 && !memcmp(type, kMime, typeLen)) {
      char v[24];
      if (!jsonValue(pay, payLen, "protocol", v, sizeof v) || strcmp(v, "openspool") != 0) return false;
      s.format = TagFormat::OpenSpool;
      jsonValue(pay, payLen, "type", s.material, sizeof s.material);
      jsonValue(pay, payLen, "brand", s.variant, sizeof s.variant);
      if (jsonValue(pay, payLen, "color_hex", v, sizeof v)) {
        const char* c = v[0] == '#' ? v + 1 : v;
        bool ok = strlen(c) >= 6;
        for (int i = 0; ok && i < 3; ++i) {
          int hi = hexNib(c[i * 2]), lo = hexNib(c[i * 2 + 1]);
          ok = hi >= 0 && lo >= 0;
          if (ok) s.rgb[i] = (uint8_t)(hi << 4 | lo);
        }
        s.hasColor = ok;
      }
      if (jsonValue(pay, payLen, "min_temp", v, sizeof v)) s.nozzleMinC = (int16_t)atoi(v);
      if (jsonValue(pay, payLen, "max_temp", v, sizeof v)) s.nozzleMaxC = (int16_t)atoi(v);
      materialDryPreset(s.material, s.dryTempC, s.dryHours);
      setUidIdentity(s);
      return true;
    }
    p += typeLen + idLen + payLen;
    if (h & 0x40) break;  // ME: last record
  }
  return false;
}

// ---- drying presets ----------------------------------------------------------

struct DryPreset {
  const char* prefix;
  int16_t tempC;
  int16_t hours;
};

// First matching prefix wins, so longer names go first. These are typical
// filament-maker values; the SpacePi CFW caps the chamber at 95 C anyway.
static const DryPreset kPresets[] = {
    {"PETG", 65, 8}, {"PCTG", 65, 8}, {"PET", 65, 8},  {"PLA", 50, 8},  {"ABS", 80, 8},
    {"ASA", 80, 8},  {"TPU", 55, 8},  {"PVA", 55, 10}, {"BVOH", 55, 10}, {"HIPS", 70, 8},
    {"PPS", 90, 8},  {"PA", 85, 12},  {"PC", 80, 8},   {"PP", 60, 8},
};

bool materialDryPreset(const char* m, int16_t& tempC, int16_t& hours) {
  for (const DryPreset& p : kPresets) {
    size_t i = 0;
    while (p.prefix[i] && m[i] && toupper((unsigned char)m[i]) == p.prefix[i]) ++i;
    if (!p.prefix[i]) {
      tempC = p.tempC;
      hours = p.hours;
      return true;
    }
  }
  return false;
}

}  // namespace spx
