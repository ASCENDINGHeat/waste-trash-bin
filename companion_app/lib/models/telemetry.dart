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
  final int oledContrast;
  final bool oledFlip180;
  final bool oledInvert;
  final bool rgbEnabled;
  final int rgbBrightnessPct;
  final int rgbHoldS;
  final int servoOpenAngle;
  final int servoClosedAngle;
  final int holdOpenS;
  final int maxStuckOpenS;
  final bool pirEnabled;
  final String servoCloseSpeed;
  final int fullAlertPct;
  final int nearFullPct;
  final int settleDelayMs;
  final int ultraSamples;
  final bool deepSleepEnabled;
  final int deepSleepIdleS;
  final int ina219ShuntMohm;
  final int battCapacityMah;
  final int battLowPct;
  final String deviceName;
  final bool mqttEnabled;
  final String mqttUri;
  final bool lanEnabled;
  final int lanPort;
  final bool softapEnabled;

  const WasteBinConfig({
    this.fullCm = 10.0,
    this.emptyCm = 30.0,
    this.periodicIntervalS = 900,
    this.oledSleepTimeoutS = 0,
    this.oledUiMode = 'hud_mascot',
    this.oledContrast = 207,
    this.oledFlip180 = false,
    this.oledInvert = false,
    this.rgbEnabled = true,
    this.rgbBrightnessPct = 100,
    this.rgbHoldS = 5,
    this.servoOpenAngle = 180,
    this.servoClosedAngle = 0,
    this.holdOpenS = 3,
    this.maxStuckOpenS = 30,
    this.pirEnabled = true,
    this.servoCloseSpeed = 'normal',
    this.fullAlertPct = 95,
    this.nearFullPct = 85,
    this.settleDelayMs = 400,
    this.ultraSamples = 5,
    this.deepSleepEnabled = false,
    this.deepSleepIdleS = 15,
    this.ina219ShuntMohm = 100,
    this.battCapacityMah = 2400,
    this.battLowPct = 15,
    this.deviceName = '',
    this.mqttEnabled = true,
    this.mqttUri = 'mqtt://broker.hivemq.com:1883',
    this.lanEnabled = true,
    this.lanPort = 80,
    this.softapEnabled = false,
  });

  WasteBinConfig copyWith({
    double? fullCm,
    double? emptyCm,
    int? periodicIntervalS,
    int? oledSleepTimeoutS,
    String? oledUiMode,
    int? oledContrast,
    bool? oledFlip180,
    bool? oledInvert,
    bool? rgbEnabled,
    int? rgbBrightnessPct,
    int? rgbHoldS,
    int? servoOpenAngle,
    int? servoClosedAngle,
    int? holdOpenS,
    int? maxStuckOpenS,
    bool? pirEnabled,
    String? servoCloseSpeed,
    int? fullAlertPct,
    int? nearFullPct,
    int? settleDelayMs,
    int? ultraSamples,
    bool? deepSleepEnabled,
    int? deepSleepIdleS,
    int? ina219ShuntMohm,
    int? battCapacityMah,
    int? battLowPct,
    String? deviceName,
    bool? mqttEnabled,
    String? mqttUri,
    bool? lanEnabled,
    int? lanPort,
    bool? softapEnabled,
  }) {
    return WasteBinConfig(
      fullCm: fullCm ?? this.fullCm,
      emptyCm: emptyCm ?? this.emptyCm,
      periodicIntervalS: periodicIntervalS ?? this.periodicIntervalS,
      oledSleepTimeoutS: oledSleepTimeoutS ?? this.oledSleepTimeoutS,
      oledUiMode: oledUiMode ?? this.oledUiMode,
      oledContrast: oledContrast ?? this.oledContrast,
      oledFlip180: oledFlip180 ?? this.oledFlip180,
      oledInvert: oledInvert ?? this.oledInvert,
      rgbEnabled: rgbEnabled ?? this.rgbEnabled,
      rgbBrightnessPct: rgbBrightnessPct ?? this.rgbBrightnessPct,
      rgbHoldS: rgbHoldS ?? this.rgbHoldS,
      servoOpenAngle: servoOpenAngle ?? this.servoOpenAngle,
      servoClosedAngle: servoClosedAngle ?? this.servoClosedAngle,
      holdOpenS: holdOpenS ?? this.holdOpenS,
      maxStuckOpenS: maxStuckOpenS ?? this.maxStuckOpenS,
      pirEnabled: pirEnabled ?? this.pirEnabled,
      servoCloseSpeed: servoCloseSpeed ?? this.servoCloseSpeed,
      fullAlertPct: fullAlertPct ?? this.fullAlertPct,
      nearFullPct: nearFullPct ?? this.nearFullPct,
      settleDelayMs: settleDelayMs ?? this.settleDelayMs,
      ultraSamples: ultraSamples ?? this.ultraSamples,
      deepSleepEnabled: deepSleepEnabled ?? this.deepSleepEnabled,
      deepSleepIdleS: deepSleepIdleS ?? this.deepSleepIdleS,
      ina219ShuntMohm: ina219ShuntMohm ?? this.ina219ShuntMohm,
      battCapacityMah: battCapacityMah ?? this.battCapacityMah,
      battLowPct: battLowPct ?? this.battLowPct,
      deviceName: deviceName ?? this.deviceName,
      mqttEnabled: mqttEnabled ?? this.mqttEnabled,
      mqttUri: mqttUri ?? this.mqttUri,
      lanEnabled: lanEnabled ?? this.lanEnabled,
      lanPort: lanPort ?? this.lanPort,
      softapEnabled: softapEnabled ?? this.softapEnabled,
    );
  }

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

    String parsedSpeed = fallback.servoCloseSpeed;
    final rawSpeed = json['servo_close_speed'];
    if (rawSpeed is String &&
        (rawSpeed == 'fast' || rawSpeed == 'normal' || rawSpeed == 'slow')) {
      parsedSpeed = rawSpeed;
    } else if (rawSpeed is num) {
      switch (rawSpeed.toInt()) {
        case 0:
          parsedSpeed = 'fast';
          break;
        case 2:
          parsedSpeed = 'slow';
          break;
        default:
          parsedSpeed = 'normal';
          break;
      }
    }

    final rawSamples = (json['ultra_samples'] as num?)?.toInt();
    final parsedSamples =
        (rawSamples == 3 || rawSamples == 5 || rawSamples == 7)
            ? rawSamples!
            : fallback.ultraSamples;

    final rawPort = (json['lan_port'] as num?)?.toInt();
    final parsedPort = (rawPort != null && (rawPort == 80 || (rawPort >= 1024 && rawPort <= 65535)))
        ? rawPort
        : fallback.lanPort;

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
      oledContrast:
          ((json['oled_contrast'] as num?)?.toInt() ?? fallback.oledContrast)
              .clamp(0, 255),
      oledFlip180: (json['oled_flip_180'] as bool?) ?? fallback.oledFlip180,
      oledInvert: (json['oled_invert'] as bool?) ?? fallback.oledInvert,
      rgbEnabled: (json['rgb_enabled'] as bool?) ?? fallback.rgbEnabled,
      rgbBrightnessPct: ((json['rgb_brightness_pct'] as num?)?.toInt() ??
              fallback.rgbBrightnessPct)
          .clamp(0, 100),
      rgbHoldS: ((json['rgb_hold_s'] as num?)?.toInt() ?? fallback.rgbHoldS)
          .clamp(1, 30),
      servoOpenAngle: ((json['servo_open_angle'] as num?)?.toInt() ??
              fallback.servoOpenAngle)
          .clamp(30, 180),
      servoClosedAngle: ((json['servo_closed_angle'] as num?)?.toInt() ??
              fallback.servoClosedAngle)
          .clamp(0, 90),
      holdOpenS: ((json['hold_open_s'] as num?)?.toInt() ?? fallback.holdOpenS)
          .clamp(1, 60),
      maxStuckOpenS: ((json['max_stuck_open_s'] as num?)?.toInt() ??
              fallback.maxStuckOpenS)
          .clamp(5, 120),
      pirEnabled: (json['pir_enabled'] as bool?) ?? fallback.pirEnabled,
      servoCloseSpeed: parsedSpeed,
      fullAlertPct:
          ((json['full_alert_pct'] as num?)?.toInt() ?? fallback.fullAlertPct)
              .clamp(70, 100),
      nearFullPct:
          ((json['near_full_pct'] as num?)?.toInt() ?? fallback.nearFullPct)
              .clamp(50, 95),
      settleDelayMs: ((json['settle_delay_ms'] as num?)?.toInt() ??
              fallback.settleDelayMs)
          .clamp(200, 2000),
      ultraSamples: parsedSamples,
      deepSleepEnabled:
          (json['deep_sleep_enabled'] as bool?) ?? fallback.deepSleepEnabled,
      deepSleepIdleS: ((json['deep_sleep_idle_s'] as num?)?.toInt() ??
              fallback.deepSleepIdleS)
          .clamp(15, 300),
      ina219ShuntMohm: ((json['ina219_shunt_mohm'] as num?)?.toInt() ??
              fallback.ina219ShuntMohm)
          .clamp(10, 1000),
      battCapacityMah: ((json['batt_capacity_mah'] as num?)?.toInt() ??
              fallback.battCapacityMah)
          .clamp(100, 20000),
      battLowPct:
          ((json['batt_low_pct'] as num?)?.toInt() ?? fallback.battLowPct)
              .clamp(5, 50),
      deviceName: (json['device_name'] as String?) ?? fallback.deviceName,
      mqttEnabled: (json['mqtt_enabled'] as bool?) ?? fallback.mqttEnabled,
      mqttUri: (json['mqtt_uri'] as String?) ?? fallback.mqttUri,
      lanEnabled: (json['lan_enabled'] as bool?) ?? fallback.lanEnabled,
      lanPort: parsedPort,
      softapEnabled:
          (json['softap_enabled'] as bool?) ?? fallback.softapEnabled,
    );
  }

  /// Returns a map of ONLY the fields that differ from [baseline] (without 'cmd').
  Map<String, dynamic> diffFields(WasteBinConfig baseline) {
    final diff = <String, dynamic>{};
    if ((fullCm - baseline.fullCm).abs() > 0.05) {
      diff['full_cm'] = double.parse(fullCm.toStringAsFixed(1));
    }
    if ((emptyCm - baseline.emptyCm).abs() > 0.05) {
      diff['empty_cm'] = double.parse(emptyCm.toStringAsFixed(1));
    }
    if (periodicIntervalS != baseline.periodicIntervalS) {
      diff['periodic_interval_s'] = periodicIntervalS;
    }
    if (oledSleepTimeoutS != baseline.oledSleepTimeoutS) {
      diff['oled_sleep_timeout_s'] = oledSleepTimeoutS;
    }
    if (oledUiMode != baseline.oledUiMode) {
      diff['oled_ui_mode'] = oledUiMode;
    }
    if (oledContrast != baseline.oledContrast) {
      diff['oled_contrast'] = oledContrast;
    }
    if (oledFlip180 != baseline.oledFlip180) {
      diff['oled_flip_180'] = oledFlip180;
    }
    if (oledInvert != baseline.oledInvert) {
      diff['oled_invert'] = oledInvert;
    }
    if (rgbEnabled != baseline.rgbEnabled) {
      diff['rgb_enabled'] = rgbEnabled;
    }
    if (rgbBrightnessPct != baseline.rgbBrightnessPct) {
      diff['rgb_brightness_pct'] = rgbBrightnessPct;
    }
    if (rgbHoldS != baseline.rgbHoldS) {
      diff['rgb_hold_s'] = rgbHoldS;
    }
    if (servoOpenAngle != baseline.servoOpenAngle) {
      diff['servo_open_angle'] = servoOpenAngle;
    }
    if (servoClosedAngle != baseline.servoClosedAngle) {
      diff['servo_closed_angle'] = servoClosedAngle;
    }
    if (holdOpenS != baseline.holdOpenS) {
      diff['hold_open_s'] = holdOpenS;
    }
    if (maxStuckOpenS != baseline.maxStuckOpenS) {
      diff['max_stuck_open_s'] = maxStuckOpenS;
    }
    if (pirEnabled != baseline.pirEnabled) {
      diff['pir_enabled'] = pirEnabled;
    }
    if (servoCloseSpeed != baseline.servoCloseSpeed) {
      diff['servo_close_speed'] = servoCloseSpeed;
    }
    if (fullAlertPct != baseline.fullAlertPct) {
      diff['full_alert_pct'] = fullAlertPct;
    }
    if (nearFullPct != baseline.nearFullPct) {
      diff['near_full_pct'] = nearFullPct;
    }
    if (settleDelayMs != baseline.settleDelayMs) {
      diff['settle_delay_ms'] = settleDelayMs;
    }
    if (ultraSamples != baseline.ultraSamples) {
      diff['ultra_samples'] = ultraSamples;
    }
    if (deepSleepEnabled != baseline.deepSleepEnabled) {
      diff['deep_sleep_enabled'] = deepSleepEnabled;
    }
    if (deepSleepIdleS != baseline.deepSleepIdleS) {
      diff['deep_sleep_idle_s'] = deepSleepIdleS;
    }
    if (ina219ShuntMohm != baseline.ina219ShuntMohm) {
      diff['ina219_shunt_mohm'] = ina219ShuntMohm;
    }
    if (battCapacityMah != baseline.battCapacityMah) {
      diff['batt_capacity_mah'] = battCapacityMah;
    }
    if (battLowPct != baseline.battLowPct) {
      diff['batt_low_pct'] = battLowPct;
    }
    if (deviceName.trim() != baseline.deviceName.trim()) {
      diff['device_name'] = deviceName.trim();
    }
    if (mqttEnabled != baseline.mqttEnabled) {
      diff['mqtt_enabled'] = mqttEnabled;
    }
    if (mqttUri.trim() != baseline.mqttUri.trim()) {
      diff['mqtt_uri'] = mqttUri.trim();
    }
    if (lanEnabled != baseline.lanEnabled) {
      diff['lan_enabled'] = lanEnabled;
    }
    if (lanPort != baseline.lanPort) {
      diff['lan_port'] = lanPort;
    }
    if (softapEnabled != baseline.softapEnabled) {
      diff['softap_enabled'] = softapEnabled;
    }
    return diff;
  }

  /// Partial JSON command payload containing only changed keys + 'cmd': 'configure'.
  Map<String, dynamic> diffCommandJson(WasteBinConfig baseline) {
    final fields = diffFields(baseline);
    if (fields.isEmpty) return const {};
    return {'cmd': 'configure', ...fields};
  }

  /// True when any modified field requires a device reboot to take full effect.
  bool requiresRebootComparedTo(WasteBinConfig baseline) {
    return ina219ShuntMohm != baseline.ina219ShuntMohm ||
        deviceName.trim() != baseline.deviceName.trim() ||
        lanEnabled != baseline.lanEnabled ||
        lanPort != baseline.lanPort ||
        softapEnabled != baseline.softapEnabled;
  }

  Map<String, dynamic> toCommandJson() => {
        'cmd': 'configure',
        'full_cm': double.parse(fullCm.toStringAsFixed(1)),
        'empty_cm': double.parse(emptyCm.toStringAsFixed(1)),
        'periodic_interval_s': periodicIntervalS,
        'oled_sleep_timeout_s': oledSleepTimeoutS,
        'oled_ui_mode': oledUiMode,
        'oled_contrast': oledContrast,
        'oled_flip_180': oledFlip180,
        'oled_invert': oledInvert,
        'rgb_enabled': rgbEnabled,
        'rgb_brightness_pct': rgbBrightnessPct,
        'rgb_hold_s': rgbHoldS,
        'servo_open_angle': servoOpenAngle,
        'servo_closed_angle': servoClosedAngle,
        'hold_open_s': holdOpenS,
        'max_stuck_open_s': maxStuckOpenS,
        'pir_enabled': pirEnabled,
        'servo_close_speed': servoCloseSpeed,
        'full_alert_pct': fullAlertPct,
        'near_full_pct': nearFullPct,
        'settle_delay_ms': settleDelayMs,
        'ultra_samples': ultraSamples,
        'deep_sleep_enabled': deepSleepEnabled,
        'deep_sleep_idle_s': deepSleepIdleS,
        'ina219_shunt_mohm': ina219ShuntMohm,
        'batt_capacity_mah': battCapacityMah,
        'batt_low_pct': battLowPct,
        'device_name': deviceName.trim(),
        'mqtt_enabled': mqttEnabled,
        'mqtt_uri': mqttUri.trim(),
        'lan_enabled': lanEnabled,
        'lan_port': lanPort,
        'softap_enabled': softapEnabled,
      };
}
