import 'dart:convert';

class WasteTelemetry {
  final String deviceId;
  final String trigger;
  final int fillPercent;
  final double distanceCm;
  final bool fullAlert;
  final String lidState;
  final int openCycles;
  final int wifiRssi;
  final int uptimeS;
  final bool batteryPresent;
  final int batteryPct;
  final double batteryV;
  final double batteryMa;
  final bool batteryCharging;
  final bool batteryLow;
  final DateTime timestamp;

  const WasteTelemetry({
    required this.deviceId,
    required this.trigger,
    required this.fillPercent,
    required this.distanceCm,
    required this.fullAlert,
    required this.lidState,
    required this.openCycles,
    required this.wifiRssi,
    required this.uptimeS,
    this.batteryPresent = false,
    this.batteryPct = 0,
    this.batteryV = 0.0,
    this.batteryMa = 0.0,
    this.batteryCharging = false,
    this.batteryLow = false,
    required this.timestamp,
  });

  factory WasteTelemetry.fromJson(Map<String, dynamic> json) {
    return WasteTelemetry(
      deviceId: ((json['device_id'] as String?) ?? '').trim(),
      trigger: (json['trigger'] as String?) ?? 'periodic',
      fillPercent: ((json['fill_percent'] as num?) ?? 0).toInt().clamp(0, 100),
      distanceCm: ((json['distance_cm'] as num?) ?? 30.0).toDouble(),
      fullAlert: (json['full_alert'] as bool?) ?? false,
      lidState: (json['lid_state'] as String?) ?? 'closed',
      openCycles: ((json['open_cycles'] as num?) ?? 0).toInt(),
      wifiRssi: ((json['wifi_rssi'] as num?) ?? -127).toInt(),
      uptimeS: ((json['uptime_s'] as num?) ?? 0).toInt(),
      batteryPresent: (json['battery_present'] as bool?) ?? false,
      batteryPct: ((json['battery_pct'] as num?) ?? 0).toInt().clamp(0, 100),
      batteryV: ((json['battery_v'] as num?) ?? 0.0).toDouble(),
      batteryMa: ((json['battery_ma'] as num?) ?? 0.0).toDouble(),
      batteryCharging: (json['battery_charging'] as bool?) ?? false,
      batteryLow: (json['battery_low'] as bool?) ?? false,
      timestamp: json['timestamp_ms'] != null
          ? DateTime.fromMillisecondsSinceEpoch(
              (json['timestamp_ms'] as num).toInt(),
            )
          : DateTime.now(),
    );
  }

  Map<String, dynamic> toJson() => {
        'device_id': deviceId,
        'trigger': trigger,
        'fill_percent': fillPercent,
        'distance_cm': distanceCm,
        'full_alert': fullAlert,
        'lid_state': lidState,
        'open_cycles': openCycles,
        'wifi_rssi': wifiRssi,
        'uptime_s': uptimeS,
        'battery_present': batteryPresent,
        'battery_pct': batteryPct,
        'battery_v': batteryV,
        'battery_ma': batteryMa,
        'battery_charging': batteryCharging,
        'battery_low': batteryLow,
        'timestamp_ms': timestamp.millisecondsSinceEpoch,
      };

  static WasteTelemetry? tryParse(String rawJson) {
    try {
      final decoded = jsonDecode(rawJson);
      if (decoded is Map<String, dynamic> &&
          decoded.containsKey('fill_percent')) {
        return WasteTelemetry.fromJson(decoded);
      }
    } catch (_) {}
    return null;
  }
}

class WasteBinConfig {
  final double fullCm;
  final double emptyCm;
  final int periodicIntervalS;
  final int oledSleepTimeoutS;
  final String oledUiMode;
  final int holdOpenS;
  final int battCapacityMah;
  final int battLowPct;

  const WasteBinConfig({
    this.fullCm = 10.0,
    this.emptyCm = 30.0,
    this.periodicIntervalS = 900,
    this.oledSleepTimeoutS = 0,
    this.oledUiMode = 'hud_mascot',
    this.holdOpenS = 3,
    this.battCapacityMah = 2400,
    this.battLowPct = 15,
  });

  factory WasteBinConfig.fromStatusJson(
    Map<String, dynamic> json, {
    WasteBinConfig fallback = const WasteBinConfig(),
  }) {
    String parsedMode = fallback.oledUiMode;
    final rawMode = json['oled_ui_mode'];
    if (rawMode is String && rawMode.isNotEmpty) {
      parsedMode = rawMode;
    } else if (rawMode is num) {
      switch (rawMode.toInt()) {
        case 0:
          parsedMode = 'hud_mascot';
          break;
        case 1:
          parsedMode = 'split_dashboard';
          break;
        case 2:
          parsedMode = 'mascot_only';
          break;
      }
    }

    return WasteBinConfig(
      fullCm: ((json['full_cm'] as num?)?.toDouble() ?? fallback.fullCm)
          .clamp(1.1, 400.0),
      emptyCm: ((json['empty_cm'] as num?)?.toDouble() ?? fallback.emptyCm)
          .clamp(1.1, 400.0),
      periodicIntervalS: ((json['periodic_interval_s'] as num?)?.toInt() ??
              fallback.periodicIntervalS)
          .clamp(30, 86400),
      oledSleepTimeoutS: ((json['oled_sleep_timeout_s'] as num?)?.toInt() ??
              fallback.oledSleepTimeoutS)
          .clamp(0, 3600),
      oledUiMode: parsedMode,
      holdOpenS: ((json['hold_open_s'] as num?)?.toInt() ?? fallback.holdOpenS)
          .clamp(1, 60),
      battCapacityMah: ((json['batt_capacity_mah'] as num?)?.toInt() ??
              fallback.battCapacityMah)
          .clamp(100, 20000),
      battLowPct:
          ((json['batt_low_pct'] as num?)?.toInt() ?? fallback.battLowPct)
              .clamp(5, 50),
    );
  }

  Map<String, dynamic> toCommandJson() => {
        'cmd': 'configure',
        'full_cm': fullCm,
        'empty_cm': emptyCm,
        'periodic_interval_s': periodicIntervalS,
        'oled_sleep_timeout_s': oledSleepTimeoutS,
        'oled_ui_mode': oledUiMode,
        'hold_open_s': holdOpenS,
        'batt_capacity_mah': battCapacityMah,
        'batt_low_pct': battLowPct,
      };
}
