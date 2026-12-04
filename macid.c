//
//  macid.c — the identifier side of Hackintool's System report as a CLI:
//  reads the Mac identifiers and the iMessage keys from the IORegistry and
//  decodes / generates serials with the bundled macserial (MacSerial/).
//
//  Plain C (no ARC, no Objective-C) so it builds against the 10.6 SDK.
//  macserial.c is included directly to reach its static helpers without
//  modifying it; do not also link macserial.c.
//

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <ifaddrs.h>
#include <net/if_dl.h>

#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <IOKit/IOKitLib.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "macserial.c"
#pragma clang diagnostic pop

#define APPLE_GUID "4D1EDE05-38C7-4A6A-9CC6-4BCCA8B38C14:"
#define VALUE_SIZE 1024

static const char * const IMessageKeys[] = { "Gq3489ugfi", "Fyp98tpgj", "kbjfrfpoJU", "oycqAZloTNDm", "abKPld1EcMni" };

// MARK: - Registry

/// A retained copy of a property of the entry at an IORegistry path, or NULL.
static CFTypeRef copyProperty(const char *path, CFStringRef key) {
  io_registry_entry_t entry = IORegistryEntryFromPath(kIOMasterPortDefault, path);
  if (!entry)
    return NULL;
  CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
  IOObjectRelease(entry);
  return value;
}

/// A retained copy of a property of the first service matching a class, or NULL.
static CFTypeRef copyServiceProperty(const char *className, CFStringRef key) {
  CFMutableDictionaryRef matching = IOServiceMatching(className);
  if (!matching)
    return NULL;
  io_service_t service = IOServiceGetMatchingService(kIOMasterPortDefault, matching);
  if (!service)
    return NULL;
  CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);
  IOObjectRelease(service);
  return value;
}

static bool isData(CFTypeRef value) {
  return value && CFGetTypeID(value) == CFDataGetTypeID();
}

/// Copies a CFString, or the bytes of CFData up to their first NUL, as a C string
/// (Hackintool's IOValue.string). False for any other type or if it does not fit.
static bool stringValue(CFTypeRef value, char *dst, size_t sz) {
  if (!value)
    return false;
  if (CFGetTypeID(value) == CFStringGetTypeID())
    return CFStringGetCString(value, dst, sz, kCFStringEncodingUTF8);
  if (isData(value)) {
    CFIndex length = CFDataGetLength(value), n = 0;
    const UInt8 *bytes = CFDataGetBytePtr(value);
    while (n < length && bytes[n] != 0)
      n++;
    if (n == 0 || n >= (CFIndex)sz)
      return false;
    memcpy(dst, bytes, n);
    dst[n] = 0;
    return true;
  }
  return false;
}

/// A property of the entry at `path` as a C string; NULL if the entry, the property
/// or a string form is missing. The result is owned by the caller.
static char *copyStringProperty(const char *path, CFStringRef key) {
  char buffer[VALUE_SIZE];
  CFTypeRef value = copyProperty(path, key);
  bool ok = stringValue(value, buffer, sizeof buffer);
  if (value)
    CFRelease(value);
  return ok ? strdup(buffer) : NULL;
}

/// Uppercase hex without separators (Data.hexString()).
static void hexString(CFDataRef data, char *dst, size_t sz) {
  const UInt8 *bytes = CFDataGetBytePtr(data);
  CFIndex length = CFDataGetLength(data);
  size_t pos = 0;
  for (CFIndex i = 0; i < length && pos + 3 < sz; i++)
    pos += (size_t)snprintf(dst + pos, sz - pos, "%02X", bytes[i]);
}

static void printItem(const char *label, const char *value) {
  printf("  %-22s %s\n", label, value ? value : "(absent)");
}

// MARK: - System report (SystemReport.swift)

static void printOS(void) {
  SInt32 major = 0, minor = 0, fix = 0;
  Gestalt(gestaltSystemVersionMajor, &major);
  Gestalt(gestaltSystemVersionMinor, &minor);
  Gestalt(gestaltSystemVersionBugFix, &fix);
  const char *name = "macOS";
  if (major == 10)
    name = minor < 8 ? "Mac OS X" : minor < 12 ? "OS X" : "macOS";
  char build[64] = {0};
  size_t buildLength = sizeof build;
  if (sysctlbyname("kern.osversion", build, &buildLength, NULL, 0) != 0)
    build[0] = 0;
  char os[160];
  snprintf(os, sizeof os, "%s %ld.%ld.%ld", name, (long)major, (long)minor, (long)fix);
  if (build[0])
    snprintf(os + strlen(os), sizeof os - strlen(os), " (Build %s)", build);
  printItem("OS", os);
}

/// The SMBIOS system UUID from IODeviceTree:/efi/platform, 16 bytes as a UUID.
static char *systemID(void) {
  CFTypeRef value = copyProperty("IODeviceTree:/efi/platform", CFSTR("system-id"));
  if (!isData(value) || CFDataGetLength(value) != 16) {
    if (value)
      CFRelease(value);
    return NULL;
  }
  char hex[33];
  hexString(value, hex, sizeof hex);
  CFRelease(value);
  char *dst = malloc(37);
  snprintf(dst, 37, "%.8s-%.4s-%.4s-%.4s-%s", hex, hex + 8, hex + 12, hex + 16, hex + 20);
  return dst;
}

/// SystemInfo.isAppleSilicon.
static bool isAppleSilicon(void) {
  int64_t value = 0;
  size_t length = sizeof value;
  return sysctlbyname("hw.optional.arm64", &value, &length, NULL, 0) == 0 && value == 1;
}

/// Hackintool's MacSerial.isValidBoardSerial: 17 or 13 base-34 characters whose
/// weighted checksum is a multiple of 34.
static bool isValidBoardSerial(const char *mlb) {
  static const char alphabet[] = "0123456789ABCDEFGHJKLMNPQRSTUVWXYZ";
  size_t count = strlen(mlb);
  if (count != 17 && count != 13)
    return false;
  int checksum = 0;
  for (size_t i = 0; i < count; i++) {
    const char *found = mlb[i] ? strchr(alphabet, mlb[i]) : NULL;
    if (!found)
      return false;
    checksum += (((i & 1) == (count & 1)) ? 3 : 1) * (int)(found - alphabet);
  }
  return checksum % 34 == 0;
}

/// The MAC address of en0, the built-in Ethernet (or Wi-Fi) port. That is what macOS
/// uses as the ROM on a real Intel Mac when NVRAM has no ROM variable.
static bool primaryMAC(uint8_t mac[6]) {
  struct ifaddrs *interfaces = NULL;
  if (getifaddrs(&interfaces) != 0)
    return false;
  bool found = false;
  for (struct ifaddrs *ifa = interfaces; ifa; ifa = ifa->ifa_next) {
    if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_LINK || strcmp(ifa->ifa_name, "en0"))
      continue;
    struct sockaddr_dl *dl = (struct sockaddr_dl *)ifa->ifa_addr;
    if (dl->sdl_alen == 6) {
      memcpy(mac, LLADDR(dl), 6);
      found = true;
    }
    break;
  }
  freeifaddrs(interfaces);
  return found;
}

/// The ROM from NVRAM or, on a real Mac, what macOS derives itself: the last 6 bytes of
/// SHA-256 of the chip ID on Apple Silicon, the MAC address of en0 on Intel. Uppercase
/// hex owned by the caller, or NULL.
static char *romValue(void) {
  CFTypeRef value = copyProperty("IODeviceTree:/options", CFSTR(APPLE_GUID "ROM"));
  char hex[VALUE_SIZE];
  bool fromNVRAM = isData(value);
  if (fromNVRAM)
    hexString(value, hex, sizeof hex);
  if (value)
    CFRelease(value);
  if (fromNVRAM)
    return strdup(hex);

  if (isAppleSilicon()) {
    value = copyProperty("IODeviceTree:/chosen", CFSTR("unique-chip-id"));
    if (!isData(value)) {
      if (value)
        CFRelease(value);
      return NULL;
    }
    uint8_t hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(CFDataGetBytePtr(value), (CC_LONG)CFDataGetLength(value), hash);
    CFRelease(value);
    const uint8_t *rom = hash + CC_SHA256_DIGEST_LENGTH - 6;
    snprintf(hex, sizeof hex, "%02X%02X%02X%02X%02X%02X", rom[0], rom[1], rom[2], rom[3], rom[4], rom[5]);
    return strdup(hex);
  }

  uint8_t mac[6];
  if (!primaryMAC(mac))
    return NULL;
  snprintf(hex, sizeof hex, "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return strdup(hex);
}

/// The board serial number: from NVRAM when that variable exists (an invalid length or
/// checksum is then flagged on Intel, as Hackintool does), otherwise from the firmware,
/// as mlb-serial-number (Apple Silicon) or processor-memory-board-serial-number (Intel).
/// ASCII, trimmed of NULs and spaces. Returns a string owned by the caller, or NULL.
static char *boardSerialNumber(void) {
  static const char * const sources[][2] = {
    { "IODeviceTree:/options", APPLE_GUID "MLB" },
    { "IODeviceTree:/", "mlb-serial-number" },
    { "IODeviceTree:/", "processor-memory-board-serial-number" },
  };
  for (size_t i = 0; i < ARRAY_SIZE(sources); i++) {
    CFStringRef key = CFStringCreateWithCString(kCFAllocatorDefault, sources[i][1], kCFStringEncodingUTF8);
    CFTypeRef value = copyProperty(sources[i][0], key);
    CFRelease(key);
    char raw[VALUE_SIZE];
    bool ok = stringValue(value, raw, sizeof raw);
    if (value)
      CFRelease(value);
    if (!ok)
      continue;

    // trimmingCharacters(in: "\0 "), with NUL ending the C string.
    size_t begin = 0, end = strlen(raw);
    while (end > 0 && (raw[end - 1] == ' '))
      end--;
    while (begin < end && raw[begin] == ' ')
      begin++;
    if (begin >= end)
      continue;
    // String(data:encoding:.ascii) fails on non-ASCII bytes.
    bool ascii = true;
    for (size_t j = begin; j < end; j++)
      if ((unsigned char)raw[j] > 0x7F)
        ascii = false;
    if (!ascii)
      continue;

    char *mlb = malloc(end - begin + 64);
    memcpy(mlb, raw + begin, end - begin);
    mlb[end - begin] = 0;
    // Flagged on Intel only, as Hackintool does (Apple Silicon MLBs use another format).
    if (i == 0 && !isAppleSilicon() && !isValidBoardSerial(mlb))
      snprintf(mlb + strlen(mlb), 64, "  ⚠︎ %s", "Invalid length or checksum");
    return mlb;
  }
  return NULL;
}

// MARK: - Serials (MacSerial.swift)

/// Days since 1970-01-01 of a civil date, and the inverse (Howard Hinnant's algorithms).
static int64_t daysFromCivil(int64_t y, int m, int d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int yoe = (int)(y - era * 400);
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

static void civilFromDays(int64_t z, int *year, int *month, int *day) {
  z += 719468;
  int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = (int64_t)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  unsigned d = doy - (153 * mp + 2) / 5 + 1;
  unsigned m = mp + (mp < 10 ? 3 : -9);
  *year = (int)(y + (m <= 2));
  *month = (int)m;
  *day = (int)d;
}

/// "MM.dd.yyyy-MM.dd.yyyy" of a manufacturing week in UTC; week 53 runs to the
/// end of the year (MacSerial.weekRange).
static bool weekRange(int32_t year, int32_t week, char *dst, size_t sz) {
  if (year <= 0 || week <= 0)
    return false;
  int64_t start = daysFromCivil(year, 1, 1) + 7 * (week - 1);
  int64_t end = week == 53 ? daysFromCivil(year, 12, 31) : start + 6;
  int y, m, d;
  civilFromDays(start, &y, &m, &d);
  snprintf(dst, sz, "%02d.%02d.%04d", m, d, y);
  if (end != start) {
    size_t pos = strlen(dst);
    civilFromDays(end, &y, &m, &d);
    snprintf(dst + pos, sz - pos, "-%02d.%02d.%04d", m, d, y);
  }
  return true;
}

/// A SERIALINFO with the "unknown" markers macserial expects (MacSerialBridge).
static SERIALINFO emptyInfo(void) {
  SERIALINFO info = {
    .modelIndex  = -1,
    .decodedYear = -1,
    .decodedWeek = -1,
    .decodedCopy = -1,
    .decodedLine = -1,
    .legacyCountryIdx = -1,
    .modernCountryIdx = -1,
  };
  return info;
}

/// Decodes a legacy (11 or 12 character) serial. False when it isn't one —
/// the 2021+ 10-character random serials are not understood (MacSerial.decode).
static bool decodeSerial(const char *serial, SERIALINFO *info) {
  size_t length = strlen(serial);
  if (length != SERIAL_OLD_LEN && length != SERIAL_NEW_LEN)
    return false;
  get_serial_info(serial, info, false);
  return true;
}

/// SystemReport.serialItems.
static void printSerialItems(const SERIALINFO *info) {
  const char *country = NULL;
  if (info->legacyCountryIdx >= 0 && info->legacyCountryIdx < (int32_t)ARRAY_SIZE(AppleLegacyLocationNames))
    country = AppleLegacyLocationNames[info->legacyCountryIdx];
  else if (info->modernCountryIdx >= 0 && info->modernCountryIdx < (int32_t)ARRAY_SIZE(AppleLocationNames))
    country = AppleLocationNames[info->modernCountryIdx];
  if (country)
    printItem("Country", country);

  char year[16], week[64], line[64];
  snprintf(year, sizeof year, "%d", info->decodedYear);
  printItem("Year", info->decodedYear != -1 ? year : "???");
  if (weekRange(info->decodedYear, info->decodedWeek, week, sizeof week))
    printItem("Week", week);
  if (info->decodedCopy >= 0) {
    snprintf(line, sizeof line, "%d (copy %d)", info->decodedLine, info->decodedCopy + 1);
    printItem("Line", line);
  } else {
    printItem("Line", "???");
  }
  printItem("Model", info->appleModel ? info->appleModel : "???");
  printItem("Model Identifier", info->modelIndex >= 0 ? ApplePlatformData[info->modelIndex].productName : "???");
  printItem("Valid", info->valid ? "Possibly" : "Unlikely");
}

static void printDecodedSerial(const char *serial) {
  SERIALINFO info;
  if (decodeSerial(serial, &info))
    printSerialItems(&info);
  else
    printItem("Valid", "Unlikely");
}

/// MacSerial.generate: a random valid serial, board serial (MLB) and SmUUID for a
/// model. With a NULL identifier, for this Mac's model (macserial's --generate).
static int generate(const char *app, const char *modelIdentifier) {
  SERIALINFO info = emptyInfo();
  if (modelIdentifier) {
    int32_t i;
    for (i = 0; i < APPLE_MODEL_MAX; i++)
      if (!strcmp(ApplePlatformData[i].productName, modelIdentifier))
        break;
    if (i == APPLE_MODEL_MAX) {
      fprintf(stderr, "Unknown model \"%s\"; see `%s list`.\n", modelIdentifier, app);
      return 1;
    }
    info.modelIndex = i;
  } else {
    info.modelIndex = get_current_model();
    if (info.modelIndex < 0) {
      fprintf(stderr, "Unable to determine this Mac's model.\n");
      return 1;
    }
  }
  if (!get_serial(&info))
    return 1;

  char mlb[MLB_MAX_SIZE + 1] = {0};
  get_mlb(&info, mlb, MLB_MAX_SIZE);
  char serial[32];
  snprintf(serial, sizeof serial, "%s%s%s%s%s", info.country, info.year, info.week, info.line, info.model);
  CFUUIDRef uuid = CFUUIDCreate(kCFAllocatorDefault);
  CFStringRef uuidString = CFUUIDCreateString(kCFAllocatorDefault, uuid);
  char smuuid[64];
  CFStringGetCString(uuidString, smuuid, sizeof smuuid, kCFStringEncodingUTF8);
  CFRelease(uuidString);
  CFRelease(uuid);

  printItem("Serial Number", serial);
  printItem("Board Serial Number", mlb);
  printItem("SmUUID", smuuid);
  printf("\n");
  printDecodedSerial(serial);
  return 0;
}

static int printUsage(const char *app) {
  printf(
    "usage: %s                        this Mac's identifiers, decoded serial and iMessage keys\n"
    "       %s decode <serial>        decode a serial number\n"
    "       %s generate [model]       generate serial, MLB and SmUUID for a model (default: this Mac)\n"
    "       %s verify <mlb>           verify a board serial number\n"
    "       %s list                   list the models macserial knows\n",
    app, app, app, app, app);
  return 1;
}

// MARK: - Main

int main(int argc, char *argv[]) {
  const char *app = argv[0];
  if (argc == 1) {
    char *value;
    char buffer[VALUE_SIZE];

    printf("System Info\n");
    printOS();
    // Hackintool reads the model from IOPlatformExpertDevice and the serial from IODeviceTree:/.
    CFTypeRef model = copyServiceProperty("IOPlatformExpertDevice", CFSTR("model"));
    bool ok = stringValue(model, buffer, sizeof buffer);
    if (model)
      CFRelease(model);
    printItem("Model Identifier", ok ? buffer : NULL);

    value = copyStringProperty("IODeviceTree:/", CFSTR("board-id"));
    if (!value)
      value = copyStringProperty("IODeviceTree:/", CFSTR("target-type")); // Apple Silicon
    printItem("Board ID", value);
    free(value);

    value = copyStringProperty("IODeviceTree:/rom", CFSTR("version"));
    if (!value)
      value = copyStringProperty("IODeviceTree:/chosen", CFSTR("firmware-version")); // Apple Silicon
    printItem("FW Version", value);
    free(value);

    char *serial = copyStringProperty("IODeviceTree:/", CFSTR("IOPlatformSerialNumber"));
    printItem("Serial Number", serial);

    value = copyStringProperty("IODeviceTree:/", CFSTR("IOPlatformUUID"));
    printItem("Hardware UUID", value);
    free(value);

    value = systemID();
    printItem("System ID", value);
    free(value);

    value = romValue();
    printItem("ROM", value);
    free(value);

    value = boardSerialNumber();
    printItem("Board Serial Number", value);
    free(value);

    printf("\nSerial Info\n");
    if (serial)
      printDecodedSerial(serial);
    else
      printItem("Valid", "Unlikely");
    free(serial);

    printf("\niMessage Keys\n");
    // Platform keys macOS publishes on IOPower:/ that iMessage and FaceTime activation rely on.
    for (size_t i = 0; i < ARRAY_SIZE(IMessageKeys); i++) {
      CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, IMessageKeys[i], kCFStringEncodingUTF8);
      CFTypeRef key = copyProperty("IOPower:/", name);
      CFRelease(name);
      if (isData(key)) {
        hexString(key, buffer, sizeof buffer);
        printItem(IMessageKeys[i], buffer);
      } else {
        printItem(IMessageKeys[i], NULL);
      }
      if (key)
        CFRelease(key);
    }
    return 0;
  }

  if (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
    printUsage(app);
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "list")) {
    for (int32_t i = 0; i < APPLE_MODEL_MAX; i++)
      puts(ApplePlatformData[i].productName);
    return 0;
  }
  if (argc == 3 && !strcmp(argv[1], "decode")) {
    SERIALINFO info;
    if (!decodeSerial(argv[2], &info)) {
      printItem("Valid", "Unlikely");
      return 1;
    }
    printSerialItems(&info);
    return info.valid ? 0 : 1;
  }
  if (argc == 3 && !strcmp(argv[1], "verify")) {
    bool valid = isValidBoardSerial(argv[2]);
    printf("%s: %s\n", valid ? "Valid" : "Invalid", argv[2]);
    return valid ? 0 : 1;
  }
  if (argc <= 3 && !strcmp(argv[1], "generate"))
    return generate(app, argc == 3 ? argv[2] : NULL);

  return printUsage(app);
}
