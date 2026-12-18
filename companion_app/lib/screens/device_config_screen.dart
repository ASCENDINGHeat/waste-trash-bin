import 'package:flutter/material.dart';
import '../models/telemetry.dart';
import '../services/waste_connection_service.dart';

class DeviceConfigScreen extends StatefulWidget {
  final WasteConnectionService service;

  const DeviceConfigScreen({super.key, required this.service});

  @override
  State<DeviceConfigScreen> createState() => _DeviceConfigScreenState();
}

class _DeviceConfigScreenState extends State<DeviceConfigScreen>
    with SingleTickerProviderStateMixin {
  late final TabController _tabController;
  late WasteBinConfig _baseline;
  late WasteBinConfig _draft;

  late final TextEditingController _deviceNameCtrl;
  late final TextEditingController _mqttUriCtrl;
  late final TextEditingController _lanPortCtrl;
  late final TextEditingController _fullCmCtrl;
  late final TextEditingController _emptyCmCtrl;

  bool _saving = false;
  bool _actionBusy = false;

  @override
  void initState() {
    super.initState();
    _tabController = TabController(length: 5, vsync: this);
    _baseline = widget.service.binConfig;
    _draft = _baseline;

    _deviceNameCtrl = TextEditingController(text: _draft.deviceName);
    _mqttUriCtrl = TextEditingController(text: _draft.mqttUri);
    _lanPortCtrl = TextEditingController(text: _draft.lanPort.toString());
    _fullCmCtrl = TextEditingController(text: _draft.fullCm.toStringAsFixed(1));
    _emptyCmCtrl =
        TextEditingController(text: _draft.emptyCm.toStringAsFixed(1));
  }

  @override
  void dispose() {
    _tabController.dispose();
    _deviceNameCtrl.dispose();
    _mqttUriCtrl.dispose();
    _lanPortCtrl.dispose();
    _fullCmCtrl.dispose();
    _emptyCmCtrl.dispose();
    super.dispose();
  }

  int get _dirtyCount => _draft.diffFields(_baseline).length;

  void _discardChanges() {
    setState(() {
      _draft = _baseline;
      _deviceNameCtrl.text = _baseline.deviceName;
      _mqttUriCtrl.text = _baseline.mqttUri;
      _lanPortCtrl.text = _baseline.lanPort.toString();
      _fullCmCtrl.text = _baseline.fullCm.toStringAsFixed(1);
      _emptyCmCtrl.text = _baseline.emptyCm.toStringAsFixed(1);
    });
  }

  void _showSnack(String message, {bool isError = false}) {
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(message),
        backgroundColor: isError ? Colors.redAccent : const Color(0xFF1B5E20),
      ),
    );
  }

  Future<bool> _confirmDialog({
    required String title,
    required String body,
    required String confirmLabel,
    bool isDestructive = false,
  }) async {
    final res = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text(title),
        content: Text(body),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(ctx, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            style: isDestructive
                ? FilledButton.styleFrom(backgroundColor: Colors.redAccent)
                : null,
            onPressed: () => Navigator.pop(ctx, true),
            child: Text(confirmLabel),
          ),
        ],
      ),
    );
    return res == true;
  }

  Future<void> _saveChanges() async {
    if (_saving) return;

    // Validate distance sensor inputs (firmware supports 1.1..400.0 cm, full < empty)
    final parsedFull = double.tryParse(_fullCmCtrl.text.trim());
    final parsedEmpty = double.tryParse(_emptyCmCtrl.text.trim());
    if (parsedFull == null || parsedFull < 1.1 || parsedFull > 400.0) {
      _showSnack(
        '100% Full distance must be between 1.1 and 400.0 cm.',
        isError: true,
      );
      _tabController.animateTo(1);
      return;
    }
    if (parsedEmpty == null || parsedEmpty < 1.1 || parsedEmpty > 400.0) {
      _showSnack(
        '0% Empty depth must be between 1.1 and 400.0 cm.',
        isError: true,
      );
      _tabController.animateTo(1);
      return;
    }
    final normalizedFull = double.parse(parsedFull.toStringAsFixed(1));
    final normalizedEmpty = double.parse(parsedEmpty.toStringAsFixed(1));
    if (normalizedFull >= normalizedEmpty) {
      _showSnack(
        '100% Full distance must be strictly less than 0% Empty depth.',
        isError: true,
      );
      _tabController.animateTo(1);
      return;
    }

    // Validate LAN port input
    final parsedPort = int.tryParse(_lanPortCtrl.text.trim());
    if (parsedPort == null ||
        !(parsedPort == 80 || (parsedPort >= 1024 && parsedPort <= 65535))) {
      _showSnack(
        'LAN port must be 80 or between 1024 and 65535.',
        isError: true,
      );
      _tabController.animateTo(4);
      return;
    }

    final candidate = _draft.copyWith(
      fullCm: normalizedFull,
      emptyCm: normalizedEmpty,
      deviceName: _deviceNameCtrl.text.trim(),
      mqttUri: _mqttUriCtrl.text.trim(),
      lanPort: parsedPort,
    );

    // Lockout guard when modifying LAN while actively connected over LAN
    final lanLockedOut = widget.service.transportMode == TransportMode.lan &&
        ((!candidate.lanEnabled && _baseline.lanEnabled) ||
            (candidate.lanPort != _baseline.lanPort));
    if (lanLockedOut) {
      final proceed = await _confirmDialog(
        title: 'LAN Connection Warning',
        body: !candidate.lanEnabled
            ? 'Disabling the LAN HTTP server will drop your current LAN connection after reboot. You will need BLE or MQTT to reconnect.'
            : 'Changing the LAN HTTP port to ${candidate.lanPort} will require reconnecting on the new port after reboot.',
        confirmLabel: 'Apply Anyway',
        isDestructive: true,
      );
      if (!proceed || !mounted) return;
    }

    setState(() {
      _draft = candidate;
      _saving = true;
    });

    final result = await widget.service.updateBinConfigDiff(
      candidate,
      baseline: _baseline,
    );

    if (!mounted) return;
    setState(() => _saving = false);

    if (!result.ok) {
      _showSnack(result.message, isError: true);
      return;
    }

    setState(() => _baseline = candidate);

    if (result.rebootRequired) {
      final rebootNow = await _confirmDialog(
        title: 'Reboot Required',
        body:
            'Settings were saved to NVS, but network, hostname, or INA219 shunt changes take effect after rebooting the ESP32-S3. Reboot now?',
        confirmLabel: 'Reboot Now',
      );
      if (rebootNow && mounted) {
        final ok = await widget.service.rebootDevice();
        if (!mounted) return;
        _showSnack(
          ok
              ? 'Reboot command sent. Reconnecting shortly...'
              : 'Failed to send reboot command.',
          isError: !ok,
        );
      }
    } else {
      _showSnack(result.message);
    }
  }

  Future<void> _runAction(
    Future<bool> Function() action, {
    required String successMsg,
    required String errorMsg,
  }) async {
    if (_actionBusy) return;
    setState(() => _actionBusy = true);
    final ok = await action();
    if (!mounted) return;
    setState(() => _actionBusy = false);
    _showSnack(ok ? successMsg : errorMsg, isError: !ok);
  }

  @override
  Widget build(BuildContext context) {
    final dirtyCount = _dirtyCount;

    return Scaffold(
      appBar: AppBar(
        title: const Text('Device Configuration'),
        bottom: TabBar(
          controller: _tabController,
          isScrollable: true,
          tabAlignment: TabAlignment.start,
          tabs: const [
            Tab(icon: Icon(Icons.sensor_door_outlined), text: 'Lid & Servo'),
            Tab(icon: Icon(Icons.radar), text: 'Sensor & Alerts'),
            Tab(icon: Icon(Icons.display_settings), text: 'Display & LED'),
            Tab(icon: Icon(Icons.battery_charging_full), text: 'Power'),
            Tab(icon: Icon(Icons.lan_outlined), text: 'Network & System'),
          ],
        ),
      ),
      body: TabBarView(
        controller: _tabController,
        children: [
          _buildLidServoTab(),
          _buildSensorAlertsTab(),
          _buildDisplayLedTab(),
          _buildPowerTab(),
          _buildNetworkSystemTab(),
        ],
      ),
      bottomNavigationBar: SafeArea(
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
          decoration: BoxDecoration(
            color: const Color(0xFF141A22),
            border: Border(
              top: BorderSide(
                color: Colors.white.withValues(alpha: 0.08),
              ),
            ),
          ),
          child: Row(
            children: [
              if (dirtyCount > 0)
                TextButton(
                  onPressed: _saving ? null : _discardChanges,
                  child: const Text('Discard'),
                ),
              const SizedBox(width: 8),
              Expanded(
                child: FilledButton.icon(
                  icon: _saving
                      ? const SizedBox(
                          width: 16,
                          height: 16,
                          child: CircularProgressIndicator(strokeWidth: 2),
                        )
                      : const Icon(Icons.save_outlined),
                  label: Text(
                    _saving
                        ? 'Applying...'
                        : dirtyCount > 0
                            ? 'Save $dirtyCount Change${dirtyCount == 1 ? '' : 's'}'
                            : 'All Changes Saved',
                  ),
                  onPressed: (_saving || dirtyCount == 0) ? null : _saveChanges,
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Widget _sectionHeader(String title, {String? badge}) {
    return Padding(
      padding: const EdgeInsets.only(top: 12, bottom: 8),
      child: Row(
        children: [
          Text(
            title,
            style: const TextStyle(
              fontSize: 15,
              fontWeight: FontWeight.w700,
              color: Color(0xFF00E676),
            ),
          ),
          if (badge != null) ...[
            const SizedBox(width: 8),
            Container(
              padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 2),
              decoration: BoxDecoration(
                color: Colors.amber.withValues(alpha: 0.16),
                borderRadius: BorderRadius.circular(12),
                border: Border.all(color: Colors.amber.withValues(alpha: 0.4)),
              ),
              child: Text(
                badge,
                style: const TextStyle(fontSize: 11, color: Colors.amberAccent),
              ),
            ),
          ],
        ],
      ),
    );
  }

  // -------------------- Tab 1: Lid & Servo --------------------

  Widget _buildLidServoTab() {
    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        _sectionHeader('Servo Angles & Live Preview'),
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Text('Open Angle: ${_draft.servoOpenAngle}°'),
            OutlinedButton.icon(
              icon: const Icon(Icons.play_arrow, size: 16),
              label: const Text('Test'),
              onPressed: _actionBusy
                  ? null
                  : () => _runAction(
                        () => widget.service
                            .testServoAngle(_draft.servoOpenAngle),
                        successMsg:
                            'Testing servo at ${_draft.servoOpenAngle}°',
                        errorMsg: 'Failed to send servo test command',
                      ),
            ),
          ],
        ),
        Slider(
          value: _draft.servoOpenAngle.toDouble(),
          min: 30,
          max: 180,
          divisions: 30,
          label: '${_draft.servoOpenAngle}°',
          onChanged: (v) {
            final angle = v.round();
            setState(() {
              var closed = _draft.servoClosedAngle;
              if (closed >= angle) {
                closed = (angle - 10).clamp(0, 90);
              }
              _draft = _draft.copyWith(
                servoOpenAngle: angle,
                servoClosedAngle: closed,
              );
            });
          },
        ),
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Text('Closed Angle: ${_draft.servoClosedAngle}°'),
            OutlinedButton.icon(
              icon: const Icon(Icons.play_arrow, size: 16),
              label: const Text('Test'),
              onPressed: _actionBusy
                  ? null
                  : () => _runAction(
                        () => widget.service
                            .testServoAngle(_draft.servoClosedAngle),
                        successMsg:
                            'Testing servo at ${_draft.servoClosedAngle}°',
                        errorMsg: 'Failed to send servo test command',
                      ),
            ),
          ],
        ),
        Slider(
          value: _draft.servoClosedAngle.toDouble(),
          min: 0,
          max: 90,
          divisions: 18,
          label: '${_draft.servoClosedAngle}°',
          onChanged: (v) {
            final angle = v.round();
            if (angle < _draft.servoOpenAngle) {
              setState(() => _draft = _draft.copyWith(servoClosedAngle: angle));
            }
          },
        ),
        const SizedBox(height: 8),
        const Text('Soft-Close Speed:'),
        const SizedBox(height: 8),
        SizedBox(
          width: double.infinity,
          child: SegmentedButton<String>(
            segments: const [
              ButtonSegment(value: 'fast', label: Text('Fast')),
              ButtonSegment(value: 'normal', label: Text('Normal')),
              ButtonSegment(value: 'slow', label: Text('Slow')),
            ],
            selected: {_draft.servoCloseSpeed},
            onSelectionChanged: (sel) => setState(
              () => _draft = _draft.copyWith(servoCloseSpeed: sel.first),
            ),
          ),
        ),
        const Divider(height: 28),
        _sectionHeader('Motion & Timing'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('PIR Motion Auto-Open'),
          subtitle: const Text(
            'Disable for child-lock / app-only manual lid control.',
          ),
          value: _draft.pirEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(pirEnabled: v),
          ),
        ),
        Text('Lid Hold-Open Duration: ${_draft.holdOpenS} s'),
        Slider(
          value: _draft.holdOpenS.toDouble(),
          min: 1,
          max: 60,
          divisions: 59,
          label: '${_draft.holdOpenS} s',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(holdOpenS: v.round()),
          ),
        ),
        Text('Stuck-Sensor Max Open Timeout: ${_draft.maxStuckOpenS} s'),
        Slider(
          value: _draft.maxStuckOpenS.toDouble(),
          min: 5,
          max: 120,
          divisions: 23,
          label: '${_draft.maxStuckOpenS} s',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(maxStuckOpenS: v.round()),
          ),
        ),
        const Divider(height: 28),
        _sectionHeader('Maintenance'),
        OutlinedButton.icon(
          icon: const Icon(Icons.restart_alt),
          label: const Text('Reset Open-Cycle Counter to 0'),
          onPressed: _actionBusy
              ? null
              : () async {
                  final okConfirm = await _confirmDialog(
                    title: 'Reset Cycle Counter?',
                    body:
                        'This zeroes the persisted lid open-cycle counter stored in NVS.',
                    confirmLabel: 'Reset',
                  );
                  if (!okConfirm || !mounted) return;
                  await _runAction(
                    () => widget.service.resetOpenCycles(),
                    successMsg: 'Open-cycle counter reset to 0',
                    errorMsg: 'Failed to reset cycle counter',
                  );
                },
        ),
      ],
    );
  }

  // -------------------- Tab 2: Sensor & Alerts --------------------

  Widget _buildDistanceInput({
    required Key fieldKey,
    required TextEditingController controller,
    required ValueChanged<double> onValidChanged,
  }) {
    return SizedBox(
      width: 96,
      child: TextField(
        key: fieldKey,
        controller: controller,
        keyboardType: const TextInputType.numberWithOptions(decimal: true),
        textAlign: TextAlign.right,
        decoration: const InputDecoration(
          isDense: true,
          contentPadding: EdgeInsets.symmetric(horizontal: 10, vertical: 8),
          suffixText: 'cm',
          border: OutlineInputBorder(),
        ),
        onChanged: (raw) {
          final parsed = double.tryParse(raw.trim());
          if (parsed != null && parsed >= 1.1 && parsed <= 400.0) {
            onValidChanged(double.parse(parsed.toStringAsFixed(1)));
          }
        },
      ),
    );
  }

  Widget _buildSensorAlertsTab() {
    final fullCm = _draft.fullCm.clamp(1.1, 400.0);
    final emptyCm = _draft.emptyCm.clamp(1.1, 400.0);
    final fullSliderVal = fullCm.clamp(2.0, 50.0);
    final emptySliderVal = emptyCm.clamp(5.0, 150.0);
    final periodicMin = (_draft.periodicIntervalS / 60.0).clamp(1.0, 60.0);

    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        _sectionHeader('HC-SR04 Depth Calibration'),
        const Text(
          'Sliders adjust in 0.5 cm steps (2–50 cm full, 5–150 cm empty). Enter any custom value from 1.1 to 400.0 cm (0.1 cm precision).',
          style: TextStyle(fontSize: 12, color: Colors.white60),
        ),
        const SizedBox(height: 12),
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Expanded(
              child: Text(
                '100% Full Distance: ${fullCm.toStringAsFixed(1)} cm',
              ),
            ),
            const SizedBox(width: 8),
            _buildDistanceInput(
              fieldKey: const Key('full_cm_input'),
              controller: _fullCmCtrl,
              onValidChanged: (v) {
                setState(() => _draft = _draft.copyWith(fullCm: v));
              },
            ),
          ],
        ),
        Slider(
          value: fullSliderVal,
          min: 2.0,
          max: 50.0,
          divisions: 96,
          label: '${fullSliderVal.toStringAsFixed(1)} cm',
          onChanged: (v) {
            final snapped = double.parse(v.toStringAsFixed(1));
            setState(() {
              var nextEmpty = emptyCm;
              if (nextEmpty <= snapped + 0.5) {
                nextEmpty = (snapped + 1.0).clamp(5.0, 400.0);
                _emptyCmCtrl.text = nextEmpty.toStringAsFixed(1);
              }
              _fullCmCtrl.text = snapped.toStringAsFixed(1);
              _draft = _draft.copyWith(fullCm: snapped, emptyCm: nextEmpty);
            });
          },
        ),
        const SizedBox(height: 4),
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Expanded(
              child: Text(
                '0% Empty Depth: ${emptyCm.toStringAsFixed(1)} cm',
              ),
            ),
            const SizedBox(width: 8),
            _buildDistanceInput(
              fieldKey: const Key('empty_cm_input'),
              controller: _emptyCmCtrl,
              onValidChanged: (v) {
                setState(() => _draft = _draft.copyWith(emptyCm: v));
              },
            ),
          ],
        ),
        Slider(
          value: emptySliderVal,
          min: 5.0,
          max: 150.0,
          divisions: 290,
          label: '${emptySliderVal.toStringAsFixed(1)} cm',
          onChanged: (v) {
            final snapped = double.parse(v.toStringAsFixed(1));
            if (snapped > fullCm) {
              setState(() {
                _emptyCmCtrl.text = snapped.toStringAsFixed(1);
                _draft = _draft.copyWith(emptyCm: snapped);
              });
            }
          },
        ),
        const Divider(height: 28),
        _sectionHeader('Fill Alert Thresholds'),
        Text('Full-Bin Alert Threshold: ${_draft.fullAlertPct}%'),
        Slider(
          value: _draft.fullAlertPct.toDouble(),
          min: 70,
          max: 100,
          divisions: 30,
          label: '${_draft.fullAlertPct}%',
          onChanged: (v) {
            final fullPct = v.round();
            setState(() {
              var nearPct = _draft.nearFullPct;
              if (nearPct >= fullPct) {
                nearPct = (fullPct - 5).clamp(50, 95);
              }
              _draft = _draft.copyWith(
                fullAlertPct: fullPct,
                nearFullPct: nearPct,
              );
            });
          },
        ),
        Text('Near-Full Warning Threshold: ${_draft.nearFullPct}%'),
        Slider(
          value: _draft.nearFullPct.toDouble(),
          min: 50,
          max: 95,
          divisions: 45,
          label: '${_draft.nearFullPct}%',
          onChanged: (v) {
            final nearPct = v.round();
            if (nearPct < _draft.fullAlertPct) {
              setState(() => _draft = _draft.copyWith(nearFullPct: nearPct));
            }
          },
        ),
        const Divider(height: 28),
        _sectionHeader('Filtering & Background Scan'),
        Text('Post-Close Settle Delay: ${_draft.settleDelayMs} ms'),
        Slider(
          value: _draft.settleDelayMs.toDouble(),
          min: 200,
          max: 2000,
          divisions: 18,
          label: '${_draft.settleDelayMs} ms',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(settleDelayMs: v.round()),
          ),
        ),
        const SizedBox(height: 8),
        const Text('Ultrasonic Median Filter Pings:'),
        const SizedBox(height: 8),
        SizedBox(
          width: double.infinity,
          child: SegmentedButton<int>(
            segments: const [
              ButtonSegment(value: 3, label: Text('3 Pings (Fast)')),
              ButtonSegment(value: 5, label: Text('5 Pings')),
              ButtonSegment(value: 7, label: Text('7 Pings (Stable)')),
            ],
            selected: {_draft.ultraSamples},
            onSelectionChanged: (sel) => setState(
              () => _draft = _draft.copyWith(ultraSamples: sel.first),
            ),
          ),
        ),
        const SizedBox(height: 16),
        Text('Periodic Background Check: ${periodicMin.round()} min'),
        Slider(
          value: periodicMin,
          min: 1,
          max: 60,
          divisions: 59,
          label: '${periodicMin.round()} min',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(
              periodicIntervalS: v.round() * 60,
            ),
          ),
        ),
      ],
    );
  }

  // -------------------- Tab 3: Display & LED --------------------

  Widget _buildDisplayLedTab() {
    final sleepSec = _draft.oledSleepTimeoutS.toDouble().clamp(0.0, 120.0);

    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        _sectionHeader('Core 1 OLED Display'),
        const Text('Idle HUD Layout:'),
        const SizedBox(height: 8),
        SizedBox(
          width: double.infinity,
          child: SegmentedButton<String>(
            segments: const [
              ButtonSegment(value: 'hud_mascot', label: Text('HUD+Cat')),
              ButtonSegment(value: 'split_dashboard', label: Text('Split')),
              ButtonSegment(value: 'mascot_only', label: Text('Mascot')),
            ],
            selected: {_draft.oledUiMode},
            onSelectionChanged: (sel) => setState(
              () => _draft = _draft.copyWith(oledUiMode: sel.first),
            ),
          ),
        ),
        const SizedBox(height: 16),
        Text(
          sleepSec == 0
              ? 'OLED Auto-Sleep: Always On (0s)'
              : 'OLED Auto-Sleep: ${sleepSec.round()}s after activity',
        ),
        Slider(
          value: sleepSec,
          min: 0,
          max: 120,
          divisions: 12,
          label: sleepSec == 0 ? 'Always On' : '${sleepSec.round()}s',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(oledSleepTimeoutS: v.round()),
          ),
        ),
        Text(
          'OLED Contrast / Brightness: ${_draft.oledContrast} (${((_draft.oledContrast / 255) * 100).round()}%)',
        ),
        Slider(
          value: _draft.oledContrast.toDouble(),
          min: 0,
          max: 255,
          divisions: 51,
          label: '${_draft.oledContrast}',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(oledContrast: v.round()),
          ),
        ),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Flip Display 180°'),
          subtitle: const Text('Rotate SSD1306 orientation for upside-down mounting.'),
          value: _draft.oledFlip180,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(oledFlip180: v),
          ),
        ),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Global Display Invert'),
          subtitle: const Text('Invert dark/light pixels across the OLED HUD.'),
          value: _draft.oledInvert,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(oledInvert: v),
          ),
        ),
        const Divider(height: 28),
        _sectionHeader('Onboard WS2812B Status LED'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Enable RGB Status LED'),
          subtitle: const Text('Show fill-level colors & BLE pairing indicator.'),
          value: _draft.rgbEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(rgbEnabled: v),
          ),
        ),
        Text('LED Brightness: ${_draft.rgbBrightnessPct}%'),
        Slider(
          value: _draft.rgbBrightnessPct.toDouble(),
          min: 0,
          max: 100,
          divisions: 20,
          label: '${_draft.rgbBrightnessPct}%',
          onChanged: _draft.rgbEnabled
              ? (v) => setState(
                    () => _draft = _draft.copyWith(rgbBrightnessPct: v.round()),
                  )
              : null,
        ),
        Text('Fill-Level LED Hold Duration: ${_draft.rgbHoldS} s'),
        Slider(
          value: _draft.rgbHoldS.toDouble(),
          min: 1,
          max: 30,
          divisions: 29,
          label: '${_draft.rgbHoldS} s',
          onChanged: _draft.rgbEnabled
              ? (v) => setState(
                    () => _draft = _draft.copyWith(rgbHoldS: v.round()),
                  )
              : null,
        ),
      ],
    );
  }

  // -------------------- Tab 4: Power --------------------

  Widget _buildPowerTab() {
    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        _sectionHeader('RTC Deep Sleep'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Enable Deep Sleep Between Events'),
          subtitle: const Text(
            'ESP32-S3 sleeps after inactivity and wakes on PIR motion or periodic timer. LAN/BLE are unreachable while asleep.',
          ),
          value: _draft.deepSleepEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(deepSleepEnabled: v),
          ),
        ),
        Text('Deep Sleep Idle Delay: ${_draft.deepSleepIdleS} s'),
        Slider(
          value: _draft.deepSleepIdleS.toDouble(),
          min: 15,
          max: 300,
          divisions: 19,
          label: '${_draft.deepSleepIdleS} s',
          onChanged: _draft.deepSleepEnabled
              ? (v) => setState(
                    () => _draft = _draft.copyWith(deepSleepIdleS: v.round()),
                  )
              : null,
        ),
        const Divider(height: 28),
        _sectionHeader('INA219 1S Battery Monitor'),
        Text('Nominal Battery Capacity: ${_draft.battCapacityMah} mAh'),
        Slider(
          value: _draft.battCapacityMah.toDouble(),
          min: 100,
          max: 20000,
          divisions: 199,
          label: '${_draft.battCapacityMah} mAh',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(battCapacityMah: v.round()),
          ),
        ),
        Text('Low-Battery Alert Threshold: ${_draft.battLowPct}%'),
        Slider(
          value: _draft.battLowPct.toDouble(),
          min: 5,
          max: 50,
          divisions: 45,
          label: '${_draft.battLowPct}%',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(battLowPct: v.round()),
          ),
        ),
        _sectionHeader('Shunt Resistor Calibration', badge: 'Reboot'),
        Text('INA219 Shunt Value: ${_draft.ina219ShuntMohm} mΩ'),
        Slider(
          value: _draft.ina219ShuntMohm.toDouble(),
          min: 10,
          max: 1000,
          divisions: 99,
          label: '${_draft.ina219ShuntMohm} mΩ',
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(ina219ShuntMohm: v.round()),
          ),
        ),
        const SizedBox(height: 12),
        OutlinedButton.icon(
          icon: const Icon(Icons.battery_full),
          label: const Text('Sync Battery Coulomb Counter to 100%'),
          onPressed: _actionBusy
              ? null
              : () => _runAction(
                    () => widget.service.resetBatteryFull(),
                    successMsg: 'Battery SoC synced to 100%',
                    errorMsg: 'Failed to reset battery SoC',
                  ),
        ),
      ],
    );
  }

  // -------------------- Tab 5: Network & System --------------------

  Widget _buildNetworkSystemTab() {
    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        _sectionHeader('Device Identity', badge: 'Reboot'),
        TextField(
          controller: _deviceNameCtrl,
          maxLength: 31,
          decoration: const InputDecoration(
            labelText: 'Custom Device Name / mDNS Hostname',
            hintText: 'e.g. kitchen-bin (blank = smartbin_s3_<mac>)',
            border: OutlineInputBorder(),
          ),
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(deviceName: v.trim()),
          ),
        ),
        const Divider(height: 28),
        _sectionHeader('Cloud MQTT'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Enable MQTT Telemetry & Commands'),
          value: _draft.mqttEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(mqttEnabled: v),
          ),
        ),
        TextField(
          controller: _mqttUriCtrl,
          enabled: _draft.mqttEnabled,
          decoration: const InputDecoration(
            labelText: 'MQTT Broker URI',
            hintText: 'mqtt://broker.hivemq.com:1883',
            border: OutlineInputBorder(),
          ),
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(mqttUri: v.trim()),
          ),
        ),
        const Divider(height: 28),
        _sectionHeader('LAN HTTP & Fallback SoftAP', badge: 'Reboot'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Enable LAN HTTP Server & mDNS'),
          subtitle: const Text('Local REST API for telemetry, controls & GIF uploads.'),
          value: _draft.lanEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(lanEnabled: v),
          ),
        ),
        TextField(
          controller: _lanPortCtrl,
          enabled: _draft.lanEnabled,
          keyboardType: TextInputType.number,
          decoration: const InputDecoration(
            labelText: 'LAN HTTP Port (80 or 1024–65535)',
            border: OutlineInputBorder(),
          ),
          onChanged: (v) {
            final p = int.tryParse(v.trim());
            if (p != null) {
              setState(() => _draft = _draft.copyWith(lanPort: p));
            }
          },
        ),
        const SizedBox(height: 8),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Enable Fallback SoftAP (WASTE-<MAC>)'),
          subtitle: const Text(
            'Broadcasts a direct Wi-Fi AP (192.168.4.1) for router-less LAN access.',
          ),
          value: _draft.softapEnabled,
          onChanged: (v) => setState(
            () => _draft = _draft.copyWith(softapEnabled: v),
          ),
        ),
        const Divider(height: 32),
        _sectionHeader('System Actions'),
        Row(
          children: [
            Expanded(
              child: OutlinedButton.icon(
                icon: const Icon(Icons.restart_alt),
                label: const Text('Reboot Device'),
                onPressed: _actionBusy
                    ? null
                    : () async {
                        final ok = await _confirmDialog(
                          title: 'Reboot W.A.S.T.E. Node?',
                          body:
                              'The ESP32-S3 will restart and reconnect within a few seconds.',
                          confirmLabel: 'Reboot',
                        );
                        if (!ok || !mounted) return;
                        await _runAction(
                          () => widget.service.rebootDevice(),
                          successMsg: 'Reboot command sent',
                          errorMsg: 'Failed to send reboot command',
                        );
                      },
              ),
            ),
            const SizedBox(width: 12),
            Expanded(
              child: FilledButton.icon(
                style: FilledButton.styleFrom(
                  backgroundColor: Colors.redAccent,
                ),
                icon: const Icon(Icons.delete_forever),
                label: const Text('Factory Reset'),
                onPressed: _actionBusy
                    ? null
                    : () async {
                        final ok = await _confirmDialog(
                          title: 'Factory Reset NVS?',
                          body:
                              'This erases ALL saved Wi-Fi credentials, MQTT settings, calibration, and preferences from ESP32-S3 NVS, then reboots into BLE setup mode.',
                          confirmLabel: 'Erase & Reboot',
                          isDestructive: true,
                        );
                        if (!ok || !mounted) return;
                        await _runAction(
                          () => widget.service.factoryResetDevice(),
                          successMsg: 'Factory reset triggered; device rebooting',
                          errorMsg: 'Failed to trigger factory reset',
                        );
                      },
              ),
            ),
          ],
        ),
      ],
    );
  }
}
