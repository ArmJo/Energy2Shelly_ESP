#include "../config/Configuration.h"
#include "../data/DataProcessing.h"
#include <sml.h>

// ============================================================================
// Value plausibility helpers
// ============================================================================

// Power can legitimately be negative (feed-in/export), so only finiteness is checked here - no sign constraint.
bool smlPowerPlausible(double v) {
  return !isnan(v) && !isinf(v);
}

// Cumulative energy registers (Wh) are physically monotonically increasing and can never be negative or non-finite. A violation indicates a misparse.
bool smlEnergyPlausible(double v) {
  return !isnan(v) && !isinf(v) && v >= 0.0;
}

// ============================================================================
// Raw SML Output helper
// ============================================================================

void dumpSmlPayload(const byte *buf, int len) {
  DEBUG_SERIAL.printf("SML payload dump (%d bytes):\r\n", len);
  for (int i = 0; i < len; i++) {
    DEBUG_SERIAL.printf("%02Xh ", buf[i]);
  }
  DEBUG_SERIAL.println();
}

// ============================================================================
// Parsed OBIS values, presence flags, and OBIS handler table
//
// Presence flags serve two purposes:
//   a) Distinguish "field absent" from "field present and reporting 0"
//   b) For power: only set when smlPowerPlausible() passes, so an
//      implausible individual field causes the cascade to fall through
//      to the next priority tier rather than publishing garbage.
// ============================================================================

// Published energy values
double tibber_consumption = 0, tibber_production = 0;
bool   has_consumption = false, has_production = false;

// Published power values (set via the cascade in SML_FINAL)
double tibber_power    = 0;
double tibber_power_l1 = 0, tibber_power_l2 = 0, tibber_power_l3 = 0;

// Intermediate per-phase import/export values (cascade tier 1)
double power_21_7 = 0, power_22_7 = 0;
double power_41_7 = 0, power_42_7 = 0;
double power_61_7 = 0, power_62_7 = 0;

// Intermediate total import/export values (cascade tier 4 / last resort)
double power_1_7 = 0, power_2_7 = 0;

// Presence flags for all power OBIS fields
bool has_power_1_7  = false, has_power_2_7  = false;
bool has_power_16_7 = false;
bool has_power_21_7 = false, has_power_22_7 = false;
bool has_power_36_7 = false, has_power_56_7 = false, has_power_76_7 = false;
bool has_power_41_7 = false, has_power_42_7 = false;
bool has_power_61_7 = false, has_power_62_7 = false;

typedef struct {
  const unsigned char OBIS[6];
  void (*Handler)();
} OBISHandler;

// Energy handlers: presence flags set unconditionally on match;
// plausibility is checked later in SML_FINAL before calling setEnergyData().
void Consumption() { smlOBISWh(tibber_consumption); has_consumption = true; }
void Production()  { smlOBISWh(tibber_production);  has_production  = true; }

// Power handlers: presence flag is only set when smlPowerPlausible() passes,
// so a NaN/Inf value from a library scaler bug silently drops out of the
// cascade rather than poisoning an entire tier.
void Power_1_7()  { smlOBISW(power_1_7);       if (smlPowerPlausible(power_1_7))       has_power_1_7  = true; }
void Power_2_7()  { smlOBISW(power_2_7);       if (smlPowerPlausible(power_2_7))       has_power_2_7  = true; }
void Power_16_7() { smlOBISW(tibber_power);    if (smlPowerPlausible(tibber_power))    has_power_16_7 = true; }
void Power_21_7() { smlOBISW(power_21_7);      if (smlPowerPlausible(power_21_7))      has_power_21_7 = true; }
void Power_22_7() { smlOBISW(power_22_7);      if (smlPowerPlausible(power_22_7))      has_power_22_7 = true; }
void Power_36_7() { smlOBISW(tibber_power_l1); if (smlPowerPlausible(tibber_power_l1)) has_power_36_7 = true; }
void Power_41_7() { smlOBISW(power_41_7);      if (smlPowerPlausible(power_41_7))      has_power_41_7 = true; }
void Power_42_7() { smlOBISW(power_42_7);      if (smlPowerPlausible(power_42_7))      has_power_42_7 = true; }
void Power_56_7() { smlOBISW(tibber_power_l2); if (smlPowerPlausible(tibber_power_l2)) has_power_56_7 = true; }
void Power_61_7() { smlOBISW(power_61_7);      if (smlPowerPlausible(power_61_7))      has_power_61_7 = true; }
void Power_62_7() { smlOBISW(power_62_7);      if (smlPowerPlausible(power_62_7))      has_power_62_7 = true; }
void Power_76_7() { smlOBISW(tibber_power_l3); if (smlPowerPlausible(tibber_power_l3)) has_power_76_7 = true; }

// OBIS byte values verified against uni-meter Pulse.java.
// The order here only affects which handler fires within a single SML list
// entry. Power-source priority is resolved in SML_FINAL via the cascade.
OBISHandler OBISHandlers[] = {
  {{0x01, 0x00, 0x01, 0x08, 0x00, 0xff}, &Consumption}, /* 1-0: 1. 8.0*255  Energy Import Total       */
  {{0x01, 0x00, 0x02, 0x08, 0x00, 0xff}, &Production},  /* 1-0: 2. 8.0*255  Energy Export Total       */
  {{0x01, 0x00, 0x01, 0x07, 0x00, 0xff}, &Power_1_7},   /* 1-0: 1. 7.0*255  Power Import Total  [T4]  */
  {{0x01, 0x00, 0x02, 0x07, 0x00, 0xff}, &Power_2_7},   /* 1-0: 2. 7.0*255  Power Export Total  [T4]  */
  {{0x01, 0x00, 0x10, 0x07, 0x00, 0xff}, &Power_16_7},  /* 1-0:16. 7.0*255  Power Total          [T3]  */
  {{0x01, 0x00, 0x15, 0x07, 0x00, 0xff}, &Power_21_7},  /* 1-0:21. 7.0*255  Power Import L1      [T1]  */
  {{0x01, 0x00, 0x16, 0x07, 0x00, 0xff}, &Power_22_7},  /* 1-0:22. 7.0*255  Power Export L1      [T1]  */
  {{0x01, 0x00, 0x24, 0x07, 0x00, 0xff}, &Power_36_7},  /* 1-0:36. 7.0*255  Power L1             [T2]  */
  {{0x01, 0x00, 0x29, 0x07, 0x00, 0xff}, &Power_41_7},  /* 1-0:41. 7.0*255  Power Import L2      [T1]  */
  {{0x01, 0x00, 0x2a, 0x07, 0x00, 0xff}, &Power_42_7},  /* 1-0:42. 7.0*255  Power Export L2      [T1]  */
  {{0x01, 0x00, 0x38, 0x07, 0x00, 0xff}, &Power_56_7},  /* 1-0:56. 7.0*255  Power L2             [T2]  */
  {{0x01, 0x00, 0x3d, 0x07, 0x00, 0xff}, &Power_61_7},  /* 1-0:61. 7.0*255  Power Import L3      [T1]  */
  {{0x01, 0x00, 0x3e, 0x07, 0x00, 0xff}, &Power_62_7},  /* 1-0:62. 7.0*255  Power Export L3      [T1]  */
  {{0x01, 0x00, 0x4c, 0x07, 0x00, 0xff}, &Power_76_7},  /* 1-0:76. 7.0*255  Power L3             [T2]  */
  {{0, 0}}
};


// ============================================================================
// SML frame validation
// ============================================================================

enum {
  SMLPAYLOADMAXSIZE = 500
};
byte smlpayload[SMLPAYLOADMAXSIZE]{0};

// SML transport frame layout (DIN EN 62056-46 / SML v1):
//   [0..7]         1B 1B 1B 1B 01 01 01 01  start escape + version
//   [8..len-9]     <SML messages>
//   [len-8..len-5] 1B 1B 1B 1B              end escape
//   [len-4]        1A                        end marker
//   [len-3]        <padding byte count>
//   [len-2..len-1] <CRC16>
static const byte SML_START_SEQ[8] = {0x1B, 0x1B, 0x1B, 0x1B, 0x01, 0x01, 0x01, 0x01};
static const byte SML_END_ESC[4]   = {0x1B, 0x1B, 0x1B, 0x1B};

// Cheap structural sanity check (2x memcmp + 1 byte compare).
// Rejects obviously garbled/truncated responses before the parser sees them.
// The SML CRC16 is validated internally by smlState() - not duplicated here.
bool smlFrameValid(const byte *buf, int len) {
  if (len < 16) {
    return false;
  }
  if (memcmp(buf, SML_START_SEQ, sizeof(SML_START_SEQ)) != 0) {
    return false;
  }
  if (memcmp(buf + len - 8, SML_END_ESC, sizeof(SML_END_ESC)) != 0) {
    return false;
  }
  if (buf[len - 4] != 0x1A) {
    return false;
  }
  return true;
}

// ============================================================================
// Main parser
// ============================================================================

bool parseTibberPulse() {
  bool ret = false;
  int  getlength = 0;

  DEBUG_SERIAL.print(F("Querying TibberPulse raw SML: "));
  String url = "http://";
  url += String(tibber_host);
  url += String(tibber_rpc);
  url += String(tibber_nodeid);
  DEBUG_SERIAL.printf("URL:%s, user:%s\r\n", url.c_str(), tibber_user);

  http.begin(wifi_client, url);
  http.setAuthorization(tibber_user, tibber_password);
  http.setTimeout(5000);

  int httpResponseCode = http.GET();
  if (httpResponseCode > 0) {
    getlength = http.getSize();
    DEBUG_SERIAL.printf("SML response: %d bytes, HTTP %d\r\n", getlength, httpResponseCode);

    // Check 1: buffer overflow
    if (getlength <= 0 || getlength > SMLPAYLOADMAXSIZE) {
      DEBUG_SERIAL.printf("SML data length %d exceeds buffer size %d or is empty!", getlength, SMLPAYLOADMAXSIZE);
      http.end();
      return false;
    }

    WiFiClient *w = http.getStreamPtr();
    size_t bytesRead = w->readBytes(smlpayload, getlength);

    // Check 2: short read
    // smlpayload is static and not zeroed between calls. A truncated transfer
    // would leave stale tail bytes that the frame/CRC checks might not catch.
    if (bytesRead != (size_t)getlength) {
      DEBUG_SERIAL.printf("short read, expected %d bytes but got %u", getlength, (unsigned)bytesRead);
      http.end();
      return false;
    }

    // Check 3: SML frame structure
    if (!smlFrameValid(smlpayload, getlength)) {
      DEBUG_SERIAL.printf("SML frame invalid (missing start/end escape sequence)! length=%d", getlength);
      dumpSmlPayload(smlpayload, getlength);
      http.end();
      return false;
    }

    // Start Processing SML with state machine
    int           i        = 0;
    int           iHandler = 0;
    unsigned char c;
    sml_states_t  s;

    for (i = 0; i < getlength; ++i) {
      c = smlpayload[i];
      s = smlState(c);

      switch (s) {

      case SML_START:
        // Reset all intermediate values and presence flags for this cycle.
        tibber_consumption = 0; tibber_production  = 0;
        has_consumption    = false; has_production = false;
        tibber_power       = 0;
        tibber_power_l1    = 0; tibber_power_l2 = 0; tibber_power_l3 = 0;
        power_1_7  = 0; power_2_7  = 0;
        power_21_7 = 0; power_22_7 = 0;
        power_41_7 = 0; power_42_7 = 0;
        power_61_7 = 0; power_62_7 = 0;
        has_power_1_7  = false; has_power_2_7  = false;
        has_power_16_7 = false;
        has_power_21_7 = false; has_power_22_7 = false;
        has_power_36_7 = false; has_power_56_7 = false; has_power_76_7 = false;
        has_power_41_7 = false; has_power_42_7 = false;
        has_power_61_7 = false; has_power_62_7 = false;
        break;

      case SML_LISTEND:
        for (
          iHandler = 0;
          OBISHandlers[iHandler].Handler != 0 && !(smlOBISCheck(OBISHandlers[iHandler].OBIS));
          iHandler++
        );
        if (OBISHandlers[iHandler].Handler != 0) {
          OBISHandlers[iHandler].Handler();
        }
        break;

      case SML_UNEXPECTED: {
        // Unexpected SML Byte 
        // `ret` stays false - no values will be published this cycle.
        DEBUG_SERIAL.printf("Unexpected SML byte >%02X< at pos %d", smlpayload[i], i);
        dumpSmlPayload(smlpayload, getlength);
        break;
      }

      case SML_CHECKSUM_ERROR: {
        // Internal CRC16 mismatch detected by the sml.h state machine.
        // `ret` stays false - no values will be published this cycle.
        DEBUG_SERIAL.printf("SML CRC16 checksum mismatch at byte %d", i);
        dumpSmlPayload(smlpayload, getlength);
        break;
      }

      case SML_FINAL:
        // Reached only when the sml.h-internal CRC check passed.

        // --- Energy Check: only publish when at least one field was found) ---
        if (has_consumption || has_production) {
          if (smlEnergyPlausible(tibber_consumption) && smlEnergyPlausible(tibber_production)) {
            setEnergyData(tibber_consumption, tibber_production);
          } else {
            DEBUG_SERIAL.printf("implausible energy value (negative or non-finite), skipping energy update");
          }
        }

        // --- Power Cascade Check ---
        // Presence flags (set only when smlPowerPlausible() passed) decide
        // which tier fires; missing import or export partners default to 0.0.
        if (has_power_21_7 || has_power_22_7 ||
            has_power_41_7 || has_power_42_7 ||
            has_power_61_7 || has_power_62_7) {
          // Tier 1: per-phase import/export split -> netto per phase
          double l1 = power_21_7 - power_22_7;
          double l2 = power_41_7 - power_42_7;
          double l3 = power_61_7 - power_62_7;
          DEBUG_SERIAL.printf("SML power T1 (21/41/61): L1=%.1f W, L2=%.1f W, L3=%.1f W\r\n", l1, l2, l3);
          setPowerData(l1, l2, l3);

        } else if (has_power_36_7 || has_power_56_7 || has_power_76_7) {
          // Tier 2: per-phase netto
          DEBUG_SERIAL.printf("SML power T2 (36/56/76): L1=%.1f W, L2=%.1f W, L3=%.1f W\r\n",
                              tibber_power_l1, tibber_power_l2, tibber_power_l3);
          setPowerData(tibber_power_l1, tibber_power_l2, tibber_power_l3);

        } else if (has_power_16_7) {
          // Tier 3: total netto
          DEBUG_SERIAL.printf("SML power T3 (16.7): %.1f W\r\n", tibber_power);
          setPowerData(tibber_power);

        } else if (has_power_1_7 || has_power_2_7) {
          // Tier 4: total import/export split -> netto total (last resort)
          double power = power_1_7 - power_2_7;
          DEBUG_SERIAL.printf("SML power T4 (1.7/2.7): %.1f W (imp=%.1f, exp=%.1f)\r\n",
                              power, power_1_7, power_2_7);
          setPowerData(power);

        } else {
          // No plausible power field received this cycle. Do not call
          // setPowerData() at all - avoids publishing a misleading 0 W.
          DEBUG_SERIAL.println(F("SML power: no plausible OBIS field found this cycle"));
        }

        ret = true;
        break;

      default:
        break;
      }
    }

    if (!ret) {
      DEBUG_SERIAL.printf("SML state machine never reached SML_FINAL, no values updated");
    }

  } else {
    DEBUG_SERIAL.printf("HTTP request failed, error code: %d", httpResponseCode);
  }

  http.end();
  return ret;
}