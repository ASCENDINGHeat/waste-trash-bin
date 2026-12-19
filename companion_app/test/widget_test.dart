import 'dart:convert';
import 'dart:typed_data';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:image/image.dart' as img;
import 'package:shared_preferences/shared_preferences.dart';
import 'package:waste_companion/main.dart';
import 'package:waste_companion/models/telemetry.dart';
import 'package:waste_companion/services/waste_connection_service.dart';
import 'package:waste_companion/services/wbin_encoder.dart';
import 'package:waste_companion/sheets/animation_upload_sheet.dart';
import 'package:waste_companion/sheets/device_sheet.dart';

void main() {
  group('WasteTelemetry Model & Battery Parity Tests', () {
    test('Parses valid ESP32-S3 cJSON telemetry payload with battery fields and round-trips toJson',
        () {
      const raw =
          '{"device_id":"smartbin_s3_a1b2c3","trigger":"lid_close","fill_percent":75,"distance_cm":15.0,"full_alert":false,"lid_state":"closed","open_cycles":42,"wifi_rssi":-58,"uptime_s":3600,"battery_present":true,"battery_pct":79,"battery_v":3.99,"battery_ma":-320.5,"battery_charging":true,"battery_low":false}';
      final parsed = WasteTelemetry.tryParse(raw);
      expect(parsed, isNotNull);
      expect(parsed!.deviceId, 'smartbin_s3_a1b2c3');
      expect(parsed.trigger, 'lid_close');
      expect(parsed.fillPercent, 75);
      expect(parsed.distanceCm, 15.0);
      expect(parsed.fullAlert, isFalse);
      expect(parsed.lidState, 'closed');
      expect(parsed.openCycles, 42);
      expect(parsed.wifiRssi, -58);
      expect(parsed.uptimeS, 3600);
      expect(parsed.batteryPresent, isTrue);
      expect(parsed.batteryPct, 79);
      expect(parsed.batteryV, 3.99);
      expect(parsed.batteryMa, -320.5);
      expect(parsed.batteryCharging, isTrue);
      expect(parsed.batteryLow, isFalse);

      final roundTrip = WasteTelemetry.tryParse(jsonEncode(parsed.toJson()));
      expect(roundTrip, isNotNull);
      expect(roundTrip!.deviceId, 'smartbin_s3_a1b2c3');
      expect(roundTrip.fillPercent, 75);
      expect(roundTrip.openCycles, 42);
      expect(roundTrip.batteryPresent, isTrue);
      expect(roundTrip.batteryPct, 79);
      expect(roundTrip.batteryCharging, isTrue);
    });

    test('Parses low-battery telemetry state and empty deviceId fallback', () {
      const raw =
          '{"fill_percent":20,"distance_cm":26.0,"battery_present":true,"battery_pct":11,"battery_v":3.42,"battery_ma":65.0,"battery_charging":false,"battery_low":true}';
      final parsed = WasteTelemetry.tryParse(raw);
      expect(parsed, isNotNull);
      expect(parsed!.deviceId, isEmpty);
      expect(parsed.batteryPresent, isTrue);
      expect(parsed.batteryPct, 11);
      expect(parsed.batteryLow, isTrue);
      expect(parsed.batteryCharging, isFalse);
    });

    test('Ignores initial BLE booting placeholder and malformed JSON gracefully',
        () {
      expect(WasteTelemetry.tryParse('{"status":"booting"}'), isNull);
      expect(WasteTelemetry.tryParse('{"alert":"bin_full"}'), isNull);
      expect(WasteTelemetry.tryParse('not_valid_json'), isNull);
      expect(WasteTelemetry.tryParse(''), isNull);
    });

    test('Clamps out-of-range fill_percent values to [0, 100]', () {
      final low =
          WasteTelemetry.tryParse('{"fill_percent":-20,"distance_cm":35.0}');
      final high =
          WasteTelemetry.tryParse('{"fill_percent":135,"distance_cm":5.0}');
      expect(low, isNotNull);
      expect(high, isNotNull);
      expect(low!.fillPercent, 0);
      expect(high!.fillPercent, 100);
    });
  });

  group('WasteBinConfig Command Serialization & Status Parsing Tests', () {
    test('toCommandJson matches firmware configure schema', () {
      const cfg = WasteBinConfig(
        fullCm: 10.0,
        emptyCm: 30.0,
        periodicIntervalS: 900,
        oledSleepTimeoutS: 30,
        oledUiMode: 'split_dashboard',
        holdOpenS: 5,
        battCapacityMah: 3000,
        battLowPct: 20,
      );
      final cmd = cfg.toCommandJson();
      expect(cmd['cmd'], 'configure');
      expect(cmd['full_cm'], 10.0);
      expect(cmd['empty_cm'], 30.0);
      expect(cmd['periodic_interval_s'], 900);
      expect(cmd['oled_sleep_timeout_s'], 30);
      expect(cmd['oled_ui_mode'], 'split_dashboard');
      expect(cmd['hold_open_s'], 5);
      expect(cmd['batt_capacity_mah'], 3000);
      expect(cmd['batt_low_pct'], 20);
    });

    test('fromStatusJson parses firmware GET /api/status config fields', () {
      final cfg = WasteBinConfig.fromStatusJson({
        'full_cm': 5.0,
        'empty_cm': 15.0,
        'periodic_interval_s': 600,
        'oled_sleep_timeout_s': 45,
        'oled_ui_mode': 2,
        'hold_open_s': 4,
        'batt_capacity_mah': 2400,
        'batt_low_pct': 15,
      });
      expect(cfg.fullCm, 5.0);
      expect(cfg.emptyCm, 15.0);
      expect(cfg.periodicIntervalS, 600);
      expect(cfg.oledSleepTimeoutS, 45);
      expect(cfg.oledUiMode, 'mascot_only');
      expect(cfg.holdOpenS, 4);
      expect(cfg.battCapacityMah, 2400);
      expect(cfg.battLowPct, 15);
    });
  });

  group('WasteConnectionService Local History, Migration & Dispose Tests', () {
    test(
        'Migrates V1 history inferring deviceId when waste_device_id is empty and clears cleanly',
        () async {
      final sampleEvents = [
        jsonEncode({
          'device_id': 'smartbin_s3_ff0011',
          'trigger': 'periodic',
          'fill_percent': 40,
          'distance_cm': 22.0,
          'full_alert': false,
          'lid_state': 'closed',
          'open_cycles': 10,
          'wifi_rssi': -62,
          'uptime_s': 900,
          'timestamp_ms': 1700000000000,
        }),
        jsonEncode({
          'device_id': 'smartbin_s3_ff0011',
          'trigger': 'lid_close',
          'fill_percent': 96,
          'distance_cm': 10.8,
          'full_alert': true,
          'lid_state': 'closed',
          'open_cycles': 11,
          'wifi_rssi': -60,
          'uptime_s': 1200,
          'timestamp_ms': 1700000300000,
        }),
      ];

      SharedPreferences.setMockInitialValues({
        'waste_telemetry_history_v1': sampleEvents,
        'waste_mqtt_broker_uri': 'mqtt://mqtt.flespi.io:1883',
      });

      final service = WasteConnectionService();
      await service.init();

      expect(service.history.length, 2);
      expect(service.latestTelemetry, isNotNull);
      expect(service.latestTelemetry!.fillPercent, 96);
      expect(service.latestTelemetry!.fullAlert, isTrue);
      expect(service.activeDeviceId, 'smartbin_s3_ff0011');
      expect(service.getDevice('smartbin_s3_ff0011'), isNotNull);
      expect(service.mqttBrokerUri, 'mqtt://mqtt.flespi.io:1883');

      await service.clearHistory();
      expect(service.history, isEmpty);
      service.dispose();
    });

    test('dispose() guards subsequent notifyListeners() safely', () {
      final service = WasteConnectionService();
      service.dispose();
      expect(() => service.notifyListeners(), returnsNormally);
    });
  });

  group('Mocked HTTP Client LAN REST Tests', () {
    test('connectLan, openLid, closeLid, triggerMeasureNow, and updateBinConfig hit expected endpoints',
        () async {
      SharedPreferences.setMockInitialValues({});
      final requests = <String>[];
      final bodies = <String, Map<String, dynamic>>{};

      final mockClient = MockClient((req) async {
        final key = '${req.method} ${req.url.path}';
        requests.add(key);
        if (req.body.isNotEmpty) {
          bodies[key] = jsonDecode(req.body) as Map<String, dynamic>;
        }
        if (req.url.path == '/api/status') {
          return http.Response(
            jsonEncode({
              'device_id': 'smartbin_s3_869d94',
              'trigger': 'boot',
              'fill_percent': 44,
              'distance_cm': 10.6,
              'full_alert': false,
              'lid_state': 'closed',
              'open_cycles': 167,
              'wifi_rssi': -30,
              'uptime_s': 120,
              'battery_present': true,
              'battery_pct': 79,
              'battery_v': 3.99,
              'battery_ma': 44.2,
              'battery_charging': false,
              'battery_low': false,
              'full_cm': 5.0,
              'empty_cm': 15.0,
              'hold_open_s': 3,
              'batt_capacity_mah': 2400,
              'batt_low_pct': 15,
            }),
            200,
          );
        }
        return http.Response(jsonEncode({'ok': true}), 200);
      });

      final service = WasteConnectionService(httpClient: mockClient);
      final connected = await service.connectLan(host: '192.168.1.50', port: 80);
      expect(connected, isTrue);
      expect(service.activeDeviceId, 'smartbin_s3_869d94');
      expect(service.latestTelemetry?.fillPercent, 44);
      expect(service.latestTelemetry?.batteryPresent, isTrue);
      expect(service.latestTelemetry?.batteryPct, 79);
      expect(service.binConfig.fullCm, 5.0);
      expect(service.binConfig.emptyCm, 15.0);

      expect(await service.openLid(holdSeconds: 4), isTrue);
      expect(bodies['POST /api/lid']?['action'], 'open');
      expect(bodies['POST /api/lid']?['hold_s'], 4);

      expect(await service.closeLid(), isTrue);
      expect(bodies['POST /api/lid']?['action'], 'close');

      expect(await service.triggerMeasureNow(), isTrue);
      expect(requests, contains('POST /api/measure'));

      expect(
        await service.updateBinConfig(
          const WasteBinConfig(fullCm: 6.0, emptyCm: 20.0, holdOpenS: 5),
        ),
        isTrue,
      );
      expect(bodies['POST /api/config']?['full_cm'], 6.0);
      expect(bodies['POST /api/config']?['hold_open_s'], 5);
      expect(service.binConfig.fullCm, 6.0);

      service.dispose();
    });

    test('WasteBinConfig parses extended fields, computes partial diffs & reboot detection',
        () {
      final parsed = WasteBinConfig.fromStatusJson({
        'full_cm': 8.5,
        'empty_cm': 34.0,
        'servo_open_angle': 155,
        'servo_closed_angle': 10,
        'hold_open_s': 6,
        'max_stuck_open_s': 45,
        'pir_enabled': false,
        'servo_close_speed': 'slow',
        'oled_contrast': 128,
        'oled_flip_180': true,
        'oled_invert': true,
        'rgb_enabled': false,
        'rgb_brightness_pct': 40,
        'rgb_hold_s': 8,
        'full_alert_pct': 90,
        'near_full_pct': 75,
        'settle_delay_ms': 600,
        'ultra_samples': 7,
        'deep_sleep_enabled': true,
        'deep_sleep_idle_s': 60,
        'ina219_shunt_mohm': 50,
        'device_name': 'kitchen-bin',
        'mqtt_enabled': false,
        'mqtt_uri': 'mqtt://192.168.1.10:1883',
        'lan_enabled': true,
        'lan_port': 8080,
        'softap_enabled': true,
      });

      expect(parsed.servoOpenAngle, 155);
      expect(parsed.servoClosedAngle, 10);
      expect(parsed.pirEnabled, isFalse);
      expect(parsed.servoCloseSpeed, 'slow');
      expect(parsed.oledContrast, 128);
      expect(parsed.oledFlip180, isTrue);
      expect(parsed.oledInvert, isTrue);
      expect(parsed.rgbEnabled, isFalse);
      expect(parsed.rgbBrightnessPct, 40);
      expect(parsed.fullAlertPct, 90);
      expect(parsed.nearFullPct, 75);
      expect(parsed.settleDelayMs, 600);
      expect(parsed.ultraSamples, 7);
      expect(parsed.deepSleepEnabled, isTrue);
      expect(parsed.deepSleepIdleS, 60);
      expect(parsed.ina219ShuntMohm, 50);
      expect(parsed.deviceName, 'kitchen-bin');
      expect(parsed.mqttEnabled, isFalse);
      expect(parsed.lanPort, 8080);
      expect(parsed.softapEnabled, isTrue);

      final hotOnly = parsed.copyWith(oledContrast: 200, rgbHoldS: 10);
      final hotDiff = hotOnly.diffFields(parsed);
      expect(hotDiff.keys, unorderedEquals(['oled_contrast', 'rgb_hold_s']));
      expect(hotOnly.requiresRebootComparedTo(parsed), isFalse);

      final rebootEdit = parsed.copyWith(deviceName: 'office-bin');
      expect(rebootEdit.requiresRebootComparedTo(parsed), isTrue);
      expect(
        rebootEdit.diffCommandJson(parsed),
        {'cmd': 'configure', 'device_name': 'office-bin'},
      );
    });

    test('updateBinConfigDiff sends partial diff, reads reboot_required, and routes /api/action',
        () async {
      final actions = <Map<String, dynamic>>[];
      Map<String, dynamic>? lastConfigBody;

      final mockClient = MockClient((req) async {
        if (req.method == 'GET' && req.url.path == '/api/status') {
          return http.Response(
            jsonEncode({
              'status': 'ok',
              'device_id': 'smartbin_s3_aabbcc',
              'fill_percent': 20,
              'distance_cm': 26.0,
              'full_cm': 10.0,
              'empty_cm': 30.0,
              'oled_contrast': 207,
              'ina219_shunt_mohm': 100,
            }),
            200,
          );
        }
        if (req.method == 'POST' && req.url.path == '/api/config') {
          lastConfigBody = jsonDecode(req.body) as Map<String, dynamic>;
          final needsReboot = lastConfigBody!.containsKey('ina219_shunt_mohm');
          return http.Response(
            jsonEncode({'status': 'ok', 'reboot_required': needsReboot}),
            200,
          );
        }
        if (req.method == 'POST' && req.url.path == '/api/action') {
          actions.add(jsonDecode(req.body) as Map<String, dynamic>);
          return http.Response(jsonEncode({'status': 'ok'}), 200);
        }
        return http.Response(jsonEncode({'status': 'ok'}), 200);
      });

      final service = WasteConnectionService(httpClient: mockClient);
      expect(await service.connectLan(host: '192.168.1.99', port: 80), isTrue);

      final hotRes = await service.updateBinConfigDiff(
        service.binConfig.copyWith(oledContrast: 150),
      );
      expect(hotRes.ok, isTrue);
      expect(hotRes.rebootRequired, isFalse);
      expect(lastConfigBody, {'cmd': 'configure', 'oled_contrast': 150});

      final rebootRes = await service.updateBinConfigDiff(
        service.binConfig.copyWith(ina219ShuntMohm: 50),
      );
      expect(rebootRes.ok, isTrue);
      expect(rebootRes.rebootRequired, isTrue);
      expect(lastConfigBody, {'cmd': 'configure', 'ina219_shunt_mohm': 50});

      expect(await service.testServoAngle(140), isTrue);
      expect(await service.resetOpenCycles(), isTrue);
      expect(await service.resetBatteryFull(), isTrue);
      expect(await service.rebootDevice(), isTrue);
      expect(await service.factoryResetDevice(), isTrue);

      expect(actions.map((a) => a['action']).toList(), [
        'servo_test',
        'reset_cycles',
        'reset_battery_full',
        'reboot',
        'factory_reset',
      ]);
      expect(actions.first['angle'], 140);

      service.dispose();
    });
  });

  group('.wbin (WGF1) Container & IEEE 802.3 CRC32 Tests', () {
    test(
        'Computes exact IEEE 802.3 CRC32 for standard test vectors (ASCII "123456789")',
        () {
      final asciiBytes = utf8.encode('123456789');
      final crc = Crc32Ieee.compute(asciiBytes);
      expect(crc, 0xCBF43926);
    });

    test('encodeGif dithers GIF and sets WBIN_FLAG_INVERT without double-inverting pixels',
        () {
      final whiteFrame = img.Image(width: 8, height: 8);
      img.fill(whiteFrame, color: img.ColorRgb8(255, 255, 255));
      final gifBytes = Uint8List.fromList(img.encodeGif(whiteFrame));

      final normal = WbinEncoder.encodeGif(
        gifBytes: gifBytes,
        targetFps: 15,
        stretch: true,
        invert: false,
      );
      final inverted = WbinEncoder.encodeGif(
        gifBytes: gifBytes,
        targetFps: 15,
        stretch: true,
        invert: true,
      );

      // Pixels remain identical (non-inverted); only WBIN_FLAG_INVERT differs
      expect(normal.frames.first.ssd1306Bytes,
          equals(inverted.frames.first.ssd1306Bytes));
      expect(normal.frames.first.ssd1306Bytes.every((b) => b == 0xFF), isTrue);

      final normalHdr = WbinEncoder.parseHeader(normal.wbinBytes);
      final invHdr = WbinEncoder.parseHeader(inverted.wbinBytes);
      expect(normalHdr.isInverted, isFalse);
      expect(invHdr.isInverted, isTrue);
      expect(WbinEncoder.verifyCrc32(inverted.wbinBytes), isTrue);
    });

    test(
        'Packages valid 16-byte WGF1 container header with correct field encodings',
        () {
      final frame1 = Uint8List(1024);
      final frame2 = Uint8List(1024);
      frame1[0] = 0xAA;
      frame2[1023] = 0x55;

      final packed = WbinEncoder.packageRawFrames(
        rawFrames: [frame1, frame2],
        targetFps: 20,
        invert: true,
        hudOverlay: false,
      );

      expect(packed.length, 16 + 2048);
      expect(packed[0], 0x57); // 'W'
      expect(packed[1], 0x47); // 'G'
      expect(packed[2], 0x46); // 'F'
      expect(packed[3], 0x31); // '1'

      final bd = ByteData.sublistView(packed);
      expect(bd.getUint16(4, Endian.little), 2);
      expect(packed[6], 20);
      expect(packed[7], 0x01);
      expect(bd.getUint32(8, Endian.little), 2048);

      final expectedCrc = Crc32Ieee.compute(packed.sublist(16));
      expect(bd.getUint32(12, Endian.little), expectedCrc);

      final header = WbinEncoder.parseHeader(packed);
      expect(header.magic, 'WGF1');
      expect(header.numFrames, 2);
      expect(header.targetFps, 20);
      expect(header.isInverted, isTrue);
      expect(header.hasHudOverlay, isFalse);
      expect(header.payloadBytes, 2048);
      expect(header.crc32, expectedCrc);
      expect(WbinEncoder.verifyCrc32(packed), isTrue);
    });

    test('Maps SSD1306 vertical page addressing bit positions accurately', () {
      final frameBuf = Uint8List(1024);
      frameBuf[2 * 128 + 10] = (1 << 1); // Row 17, Col 10

      final frame = WbinEncoder.frameFromSsd1306Bytes(frameBuf);
      expect(frame.ssd1306Bytes.length, 1024);
      expect(frame.previewRgba.length, 128 * 64 * 4);

      const pIdx = (17 * 128 + 10) * 4;
      expect(frame.previewRgba[pIdx], 0xFF);
      expect(frame.previewRgba[pIdx + 1], 0xFF);
      expect(frame.previewRgba[pIdx + 2], 0xFF);
      expect(frame.previewRgba[pIdx + 3], 0xFF);

      const offIdx = (16 * 128 + 10) * 4;
      expect(frame.previewRgba[offIdx], 0x00);
      expect(frame.previewRgba[offIdx + 1], 0x00);
    });

    test(
        'Enforces bounds and rejects zero frames, oversized frame counts, bad FPS, trailing bytes, and bad magic',
        () {
      expect(
        () => WbinEncoder.packageRawFrames(rawFrames: []),
        throwsArgumentError,
      );

      final tooManyFrames = List.generate(513, (_) => Uint8List(1024));
      expect(
        () => WbinEncoder.packageRawFrames(rawFrames: tooManyFrames),
        throwsArgumentError,
      );

      final badMagic = Uint8List(16 + 1024);
      badMagic.setRange(0, 4, utf8.encode('BAD!'));
      expect(() => WbinEncoder.parseHeader(badMagic), throwsFormatException);

      // Invalid targetFps (0 < 5)
      final valid = WbinEncoder.packageRawFrames(
        rawFrames: [Uint8List(1024)],
        targetFps: 15,
      );
      final badFps = Uint8List.fromList(valid);
      badFps[6] = 2;
      expect(() => WbinEncoder.parseHeader(badFps), throwsFormatException);

      // Trailing extra bytes
      final trailing = Uint8List(valid.length + 4)..setAll(0, valid);
      expect(() => WbinEncoder.parseHeader(trailing), throwsFormatException);
    });

    test('Detects corrupt CRC32 and payload length mismatches', () {
      final valid = WbinEncoder.packageRawFrames(
        rawFrames: [Uint8List(1024)],
        targetFps: 15,
      );
      expect(WbinEncoder.verifyCrc32(valid), isTrue);

      final corrupted = Uint8List.fromList(valid);
      corrupted[20] ^= 0x01;
      expect(WbinEncoder.verifyCrc32(corrupted), isFalse);

      final truncated = valid.sublist(0, valid.length - 100);
      expect(() => WbinEncoder.parseHeader(truncated), throwsFormatException);
    });

    test('Unpacks valid .wbin payload back into WbinFrame objects', () {
      final frame1 = Uint8List(1024);
      frame1[0] = 0x01;
      final packed = WbinEncoder.packageRawFrames(
        rawFrames: [frame1],
        targetFps: 15,
      );

      final unpacked = WbinEncoder.unpackFrames(packed);
      expect(unpacked.length, 1);
      expect(unpacked.first.ssd1306Bytes[0], 0x01);
      expect(unpacked.first.durationMs, 66);
    });
  });

  group('Tri-Mode Transport Router & Priority Fallback Tests', () {
    test('Resolves Priority 1 (LAN) when LAN, MQTT, and BLE are all active',
        () {
      final service = WasteConnectionService();
      service.setMockTransports(
        lan: true,
        mqtt: true,
        ble: true,
        lanHost: '192.168.1.100',
      );

      expect(service.transportMode, TransportMode.lan);
      expect(service.isLanConnected, isTrue);
      expect(service.isNodeOnline, isTrue);
      service.dispose();
    });

    test('Falls back to Priority 2 (MQTT) when LAN is disconnected', () {
      final service = WasteConnectionService();
      service.setMockTransports(lan: false, mqtt: true, ble: true);

      expect(service.transportMode, TransportMode.mqtt);
      expect(service.isMqttConnected, isTrue);
      expect(service.isNodeOnline, isTrue);
      service.dispose();
    });

    test('Falls back to Priority 3 (BLE) when LAN and MQTT are disconnected',
        () {
      final service = WasteConnectionService();
      service.setMockTransports(lan: false, mqtt: false, ble: true);

      expect(service.transportMode, TransportMode.ble);
      expect(service.isBleConnected, isTrue);
      expect(service.isNodeOnline, isTrue);
      service.dispose();
    });

    test(
        'Reports TransportMode.disconnected when all transports are inactive',
        () {
      final service = WasteConnectionService();
      service.setMockTransports(lan: false, mqtt: false, ble: false);

      expect(service.transportMode, TransportMode.disconnected);
      expect(service.isNodeOnline, isFalse);
      service.dispose();
    });

    test(
        'Rejects custom animation upload and reset when all transports are disconnected',
        () async {
      final service = WasteConnectionService();
      service.setMockTransports(lan: false, mqtt: false, ble: false);

      final uploadResult = await service.uploadCustomAnimation(Uint8List(1040));
      expect(uploadResult, isFalse);
      expect(service.statusMessage, contains('Upload unavailable'));

      final resetResult = await service.resetCustomAnimation();
      expect(resetResult, isFalse);
      expect(service.statusMessage, contains('Cannot reset'));
      service.dispose();
    });

    test('Honors explicit TransportPreference pinning over Auto priority',
        () async {
      SharedPreferences.setMockInitialValues({});
      final service = WasteConnectionService();
      service.setMockTransports(
        lan: true,
        mqtt: true,
        ble: true,
        lanHost: '192.168.1.100',
      );

      expect(service.transportMode, TransportMode.lan);

      await service.setTransportPreference(TransportPreference.mqtt);
      expect(service.transportMode, TransportMode.mqtt);

      await service.setTransportPreference(TransportPreference.ble);
      expect(service.transportMode, TransportMode.ble);

      service.setMockTransports(ble: false);
      expect(service.transportMode, TransportMode.disconnected);

      await service.setTransportPreference(TransportPreference.auto);
      expect(service.transportMode, TransportMode.lan);
      service.dispose();
    });
  });

  group('Multi-Device Connection Backend Tests', () {
    test('Maintains isolated transport, LAN host, and telemetry per device',
        () async {
      SharedPreferences.setMockInitialValues({});
      final service = WasteConnectionService();

      await service.registerDevice(
        deviceId: 'smartbin_s3_kitchen',
        alias: 'Kitchen',
        lanHost: '192.168.1.50',
        makeActive: true,
      );
      await service.registerDevice(
        deviceId: 'smartbin_s3_garage',
        alias: 'Garage',
        lanHost: '192.168.1.51',
      );

      expect(service.devices.length, 2);
      expect(service.activeDeviceId, 'smartbin_s3_kitchen');
      expect(service.activeDevice.displayName, 'Kitchen');

      service.setMockTransports(
        deviceId: 'smartbin_s3_kitchen',
        lan: true,
        mqtt: true,
        latestTelemetry: WasteTelemetry(
          deviceId: 'smartbin_s3_kitchen',
          trigger: 'periodic',
          fillPercent: 40,
          distanceCm: 22.0,
          fullAlert: false,
          lidState: 'closed',
          openCycles: 5,
          wifiRssi: -55,
          uptimeS: 100,
          timestamp: DateTime.now(),
        ),
      );
      service.setMockTransports(
        deviceId: 'smartbin_s3_garage',
        lan: false,
        ble: true,
        preferredTransport: TransportPreference.ble,
        latestTelemetry: WasteTelemetry(
          deviceId: 'smartbin_s3_garage',
          trigger: 'lid_close',
          fillPercent: 95,
          distanceCm: 9.8,
          fullAlert: true,
          lidState: 'closed',
          openCycles: 18,
          wifiRssi: -127,
          uptimeS: 200,
          timestamp: DateTime.now(),
        ),
      );

      expect(service.transportMode, TransportMode.lan);
      expect(service.lanHost, '192.168.1.50');
      expect(service.latestTelemetry?.fillPercent, 40);

      await service.selectActiveDevice('smartbin_s3_garage');
      expect(service.activeDeviceId, 'smartbin_s3_garage');
      expect(service.transportMode, TransportMode.ble);
      expect(service.preferredTransport, TransportPreference.ble);
      expect(service.lanHost, '192.168.1.51');
      expect(service.latestTelemetry?.fillPercent, 95);
      expect(service.history.length, 1);

      await service.removeDevice('smartbin_s3_garage');
      expect(service.devices.length, 1);
      expect(service.activeDeviceId, 'smartbin_s3_kitchen');
      expect(service.latestTelemetry?.fillPercent, 40);
      service.dispose();
    });

    test('Migrates legacy V1 single-device prefs and persists V2 registry',
        () async {
      SharedPreferences.setMockInitialValues({
        'waste_device_id': 'smartbin_s3_legacy',
        'waste_lan_host': '192.168.1.77',
        'waste_lan_port': 8080,
        'waste_transport_preference': 'mqtt',
      });

      final service = WasteConnectionService();
      await service.init();

      expect(service.devices.length, 1);
      expect(service.activeDeviceId, 'smartbin_s3_legacy');
      expect(service.lanHost, '192.168.1.77');
      expect(service.lanPort, 8080);
      expect(service.preferredTransport, TransportPreference.mqtt);
      service.disconnectLan(deviceId: 'smartbin_s3_legacy');
      service.dispose();
    });
  });

  group('Multi-Device UI, DeviceScreen & Sheet Integration Tests', () {
    testWidgets(
        'Renders MainPage, opens DeviceScreen with full-bin alert & battery card, and launches DeviceConfigScreen',
        (WidgetTester tester) async {
      SharedPreferences.setMockInitialValues({
        'waste_telemetry_history_v1': [
          jsonEncode({
            'device_id': 'smartbin_s3_test01',
            'trigger': 'lid_close',
            'fill_percent': 98,
            'distance_cm': 10.4,
            'full_alert': true,
            'lid_state': 'closed',
            'open_cycles': 77,
            'wifi_rssi': -55,
            'uptime_s': 7200,
            'battery_present': true,
            'battery_pct': 82,
            'battery_v': 4.02,
            'battery_ma': 45.0,
            'battery_charging': false,
            'battery_low': false,
            'timestamp_ms': 1700000000000,
          }),
        ],
      });

      final service = WasteConnectionService();
      await service.init();

      await tester.pumpWidget(WasteCompanionApp(service: service));
      await tester.pumpAndSettle();

      // Verify branding and device card on MainPage
      expect(find.text('W.A.S.T.E.'), findsOneWidget);
      expect(find.text('smartbin_s3_test01'), findsOneWidget);
      expect(find.text('98%'), findsOneWidget);
      expect(find.text('82%'), findsOneWidget);

      // Tap device card to open DeviceScreen modal sheet
      await tester.tap(find.text('smartbin_s3_test01'));
      await tester.pumpAndSettle();

      expect(find.textContaining('BIN FULL ALERT'), findsOneWidget);
      expect(find.byKey(const Key('open_lid_button')), findsOneWidget);
      expect(find.byKey(const Key('close_lid_button')), findsOneWidget);
      expect(find.byKey(const Key('measure_now_button')), findsOneWidget);

      // Scroll down inside DeviceScreen ListView to verify INA219 Battery card
      final listFinder = find.descendant(
        of: find.byType(DeviceScreen),
        matching: find.byType(Scrollable),
      );
      await tester.scrollUntilVisible(
        find.textContaining('INA219 Battery'),
        200,
        scrollable: listFinder.first,
      );
      expect(find.textContaining('INA219 Battery'), findsOneWidget);

      // Scroll back up so Calibrate is in viewport, then tap -> launches DeviceConfigScreen
      await tester.ensureVisible(find.text('Calibrate'));
      await tester.pumpAndSettle();
      await tester.tap(find.text('Calibrate'));
      await tester.pumpAndSettle();
      expect(find.text('Device Configuration'), findsOneWidget);
      expect(find.text('Lid & Servo'), findsOneWidget);
      expect(find.text('Sensor & Alerts'), findsOneWidget);
      expect(find.text('Display & LED'), findsOneWidget);
      expect(find.text('All Changes Saved'), findsOneWidget);

      // Switch to Sensor & Alerts tab and verify custom distance inputs (1.1..400.0 cm)
      await tester.tap(find.text('Sensor & Alerts'));
      await tester.pumpAndSettle();
      expect(find.byKey(const Key('full_cm_input')), findsOneWidget);
      expect(find.byKey(const Key('empty_cm_input')), findsOneWidget);
      await tester.enterText(find.byKey(const Key('full_cm_input')), '1.5');
      await tester.enterText(find.byKey(const Key('empty_cm_input')), '250.5');
      await tester.pumpAndSettle();
      expect(find.text('100% Full Distance: 1.5 cm'), findsOneWidget);
      expect(find.text('0% Empty Depth: 250.5 cm'), findsOneWidget);
      expect(find.text('Save 2 Changes'), findsOneWidget);

      service.dispose();
    });

    testWidgets(
        'Opens BleProvisionSheet from Connect FAB with blank MQTT filter default',
        (WidgetTester tester) async {
      SharedPreferences.setMockInitialValues({});
      final service = WasteConnectionService();
      service.setMockTransports(
        lan: true,
        mqtt: true,
        ble: false,
        lanHost: '192.168.1.50',
      );

      await tester.pumpWidget(WasteCompanionApp(service: service));
      await tester.pumpAndSettle();

      await tester.tap(find.byKey(const Key('add_device_fab')));
      await tester.pumpAndSettle();

      expect(find.text('Tri-Mode Connectivity & Setup'), findsOneWidget);
      expect(find.byKey(const Key('transport_selector')), findsOneWidget);
      expect(find.byKey(const Key('lan_host_field')), findsOneWidget);
      expect(find.byKey(const Key('lan_port_field')), findsOneWidget);
      expect(find.byKey(const Key('connect_lan_button')), findsOneWidget);
      expect(find.byKey(const Key('probe_mdns_button')), findsOneWidget);
      expect(find.byKey(const Key('disconnect_lan_button')), findsOneWidget);

      await tester.tap(find.byKey(const Key('use_mdns_local_button')));
      await tester.pumpAndSettle();
      expect(find.text('smartbin_s3.local'), findsOneWidget);

      await tester.tap(find.text('MQTT'));
      await tester.pumpAndSettle();
      expect(service.preferredTransport, TransportPreference.mqtt);
      expect(service.transportMode, TransportMode.mqtt);

      await tester.tap(find.byKey(const Key('disconnect_lan_button')));
      await tester.pumpAndSettle();
      expect(service.isLanConnected, isFalse);
      expect(find.byKey(const Key('disconnect_lan_button')), findsNothing);

      service.dispose();
    });

    testWidgets(
        'Renders preview canvas, scrubbing slider, and handles mocked reset in AnimationUploadSheet',
        (WidgetTester tester) async {
      final mockClient = MockClient((req) async => http.Response('{}', 200));
      final service = WasteConnectionService(httpClient: mockClient);
      service.setMockTransports(lan: true, lanHost: '192.168.1.50');

      final f1 = Uint8List(1024)..[0] = 0xFF;
      final f2 = Uint8List(1024)..[128] = 0xFF;
      final f3 = Uint8List(1024)..[256] = 0xFF;

      final testAnim = WbinAnimation(
        frames: [
          WbinEncoder.frameFromSsd1306Bytes(f1),
          WbinEncoder.frameFromSsd1306Bytes(f2),
          WbinEncoder.frameFromSsd1306Bytes(f3),
        ],
        targetFps: 15,
        invert: false,
        hudOverlay: true,
        wbinBytes: WbinEncoder.packageRawFrames(rawFrames: [f1, f2, f3]),
      );

      await tester.pumpWidget(
        MaterialApp(
          theme: ThemeData.dark(),
          home: Scaffold(
            body: AnimationUploadSheet(
              service: service,
              initialAnimation: testAnim,
            ),
          ),
        ),
      );
      await tester.pumpAndSettle();

      expect(find.text('1 / 3'), findsOneWidget);
      expect(find.byKey(const Key('frame_scrub_slider')), findsOneWidget);
      expect(find.text('Upload Animation (3 frames)'), findsOneWidget);
      expect(find.textContaining('Route: Local LAN'), findsOneWidget);

      final resetFinder = find.byKey(const Key('reset_anim_button'));
      await tester.ensureVisible(resetFinder);
      await tester.pumpAndSettle();
      await tester.tap(resetFinder);
      await tester.pumpAndSettle();
      expect(find.textContaining('Reset to compiled Dancing Cat mascot'),
          findsOneWidget);

      service.dispose();
    });
  });
}
