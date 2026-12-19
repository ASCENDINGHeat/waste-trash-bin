import 'package:flutter/material.dart';
import '../services/waste_connection_service.dart';

class CalibrationSheet extends StatefulWidget {
  final WasteConnectionService service;

  const CalibrationSheet({super.key, required this.service});

  @override
  State<CalibrationSheet> createState() => _CalibrationSheetState();
}

class _CalibrationSheetState extends State<CalibrationSheet> {
  double _fullCm = 10.0;
  double _emptyCm = 30.0;
  late final TextEditingController _fullCmCtrl;
  late final TextEditingController _emptyCmCtrl;
  double _periodicMinutes = 15.0;
  double _oledSleepSeconds = 0.0;
  String _oledUiMode = 'hud_mascot';
  double _holdOpenSeconds = 3.0;
  double _battCapacityMah = 2400.0;
  double _battLowPct = 15.0;
  bool _saving = false;

  @override
  void initState() {
    super.initState();
    final cfg = widget.service.binConfig;
    _fullCm = cfg.fullCm.clamp(1.1, 400.0);
    _emptyCm = cfg.emptyCm.clamp(1.1, 400.0);
    if (_emptyCm <= _fullCm) {
      _emptyCm = (_fullCm + 1.0).clamp(5.0, 400.0);
    }
    _fullCmCtrl = TextEditingController(text: _fullCm.toStringAsFixed(1));
    _emptyCmCtrl = TextEditingController(text: _emptyCm.toStringAsFixed(1));
    _periodicMinutes = (cfg.periodicIntervalS / 60.0).clamp(1.0, 60.0);
    _oledSleepSeconds = cfg.oledSleepTimeoutS.toDouble().clamp(0.0, 120.0);
    _oledUiMode = cfg.oledUiMode;
    _holdOpenSeconds = cfg.holdOpenS.toDouble().clamp(1.0, 60.0);
    _battCapacityMah = cfg.battCapacityMah.toDouble().clamp(100.0, 20000.0);
    _battLowPct = cfg.battLowPct.toDouble().clamp(5.0, 50.0);
  }

  @override
  void dispose() {
    _fullCmCtrl.dispose();
    _emptyCmCtrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return SingleChildScrollView(
      padding: EdgeInsets.only(
        left: 20,
        right: 20,
        top: 20,
        bottom: MediaQuery.of(context).viewInsets.bottom + 24,
      ),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Row(
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            children: [
              const Expanded(
                child: Text(
                  'Sensor & Power Calibration',
                  style: TextStyle(fontSize: 20, fontWeight: FontWeight.bold),
                ),
              ),
              IconButton(
                icon: const Icon(Icons.close),
                onPressed: () => Navigator.pop(context),
              ),
            ],
          ),
          const SizedBox(height: 4),
          const Text(
            'Updates are persisted to ESP32-S3 NVS over LAN HTTP, MQTT, or BLE GATT (0xFF06).',
            style: TextStyle(color: Colors.white60, fontSize: 13),
          ),
          const SizedBox(height: 16),

          Row(
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            children: [
              Expanded(
                child: Text(
                  '100% Full Distance: ${_fullCm.toStringAsFixed(1)} cm',
                ),
              ),
              const SizedBox(width: 8),
              SizedBox(
                width: 96,
                child: TextField(
                  controller: _fullCmCtrl,
                  keyboardType:
                      const TextInputType.numberWithOptions(decimal: true),
                  textAlign: TextAlign.right,
                  decoration: const InputDecoration(
                    isDense: true,
                    contentPadding:
                        EdgeInsets.symmetric(horizontal: 10, vertical: 8),
                    suffixText: 'cm',
                    border: OutlineInputBorder(),
                  ),
                  onChanged: (raw) {
                    final parsed = double.tryParse(raw.trim());
                    if (parsed != null && parsed >= 1.1 && parsed <= 400.0) {
                      setState(() {
                        _fullCm = double.parse(parsed.toStringAsFixed(1));
                      });
                    }
                  },
                ),
              ),
            ],
          ),
          Slider(
            value: _fullCm.clamp(2.0, 50.0),
            min: 2.0,
            max: 50.0,
            divisions: 96,
            label: '${_fullCm.clamp(2.0, 50.0).toStringAsFixed(1)} cm',
            onChanged: (v) {
              final snapped = double.parse(v.toStringAsFixed(1));
              setState(() {
                _fullCm = snapped;
                _fullCmCtrl.text = snapped.toStringAsFixed(1);
                if (_emptyCm <= _fullCm + 0.5) {
                  _emptyCm = (_fullCm + 1.0).clamp(5.0, 400.0);
                  _emptyCmCtrl.text = _emptyCm.toStringAsFixed(1);
                }
              });
            },
          ),

          Row(
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            children: [
              Expanded(
                child: Text(
                  '0% Empty Depth: ${_emptyCm.toStringAsFixed(1)} cm',
                ),
              ),
              const SizedBox(width: 8),
              SizedBox(
                width: 96,
                child: TextField(
                  controller: _emptyCmCtrl,
                  keyboardType:
                      const TextInputType.numberWithOptions(decimal: true),
                  textAlign: TextAlign.right,
                  decoration: const InputDecoration(
                    isDense: true,
                    contentPadding:
                        EdgeInsets.symmetric(horizontal: 10, vertical: 8),
                    suffixText: 'cm',
                    border: OutlineInputBorder(),
                  ),
                  onChanged: (raw) {
                    final parsed = double.tryParse(raw.trim());
                    if (parsed != null && parsed >= 1.1 && parsed <= 400.0) {
                      setState(() {
                        _emptyCm = double.parse(parsed.toStringAsFixed(1));
                      });
                    }
                  },
                ),
              ),
            ],
          ),
          Slider(
            value: _emptyCm.clamp(5.0, 150.0),
            min: 5.0,
            max: 150.0,
            divisions: 290,
            label: '${_emptyCm.clamp(5.0, 150.0).toStringAsFixed(1)} cm',
            onChanged: (v) {
              final snapped = double.parse(v.toStringAsFixed(1));
              if (snapped > _fullCm) {
                setState(() {
                  _emptyCm = snapped;
                  _emptyCmCtrl.text = snapped.toStringAsFixed(1);
                });
              }
            },
          ),

          Text('Lid Hold-Open Duration: ${_holdOpenSeconds.round()} s'),
          Slider(
            value: _holdOpenSeconds,
            min: 1.0,
            max: 60.0,
            divisions: 59,
            label: '${_holdOpenSeconds.round()} s',
            onChanged: (v) => setState(() => _holdOpenSeconds = v),
          ),

          Text('Periodic Background Check: ${_periodicMinutes.round()} min'),
          Slider(
            value: _periodicMinutes,
            min: 1.0,
            max: 60.0,
            divisions: 59,
            label: '${_periodicMinutes.round()} min',
            onChanged: (v) => setState(() => _periodicMinutes = v),
          ),

          Text(
            _oledSleepSeconds == 0
                ? 'Core 1 OLED Mode: Always On (0s)'
                : 'Core 1 OLED Auto-Sleep: ${_oledSleepSeconds.round()}s after activity',
          ),
          Slider(
            value: _oledSleepSeconds,
            min: 0.0,
            max: 120.0,
            divisions: 12,
            label: _oledSleepSeconds == 0
                ? 'Always On'
                : '${_oledSleepSeconds.round()}s',
            onChanged: (v) => setState(() => _oledSleepSeconds = v),
          ),

          const SizedBox(height: 8),
          const Text('Core 1 OLED Idle Layout:'),
          const SizedBox(height: 8),
          SizedBox(
            width: double.infinity,
            child: SegmentedButton<String>(
              segments: const [
                ButtonSegment(value: 'hud_mascot', label: Text('HUD+Cat')),
                ButtonSegment(value: 'split_dashboard', label: Text('Split')),
                ButtonSegment(value: 'mascot_only', label: Text('Mascot')),
              ],
              selected: {_oledUiMode},
              onSelectionChanged: (sel) {
                setState(() => _oledUiMode = sel.first);
              },
            ),
          ),

          const Divider(height: 24),
          const Text(
            'INA219 Battery Monitor',
            style: TextStyle(fontSize: 14, fontWeight: FontWeight.w600),
          ),
          const SizedBox(height: 8),

          Text('Battery Capacity: ${_battCapacityMah.round()} mAh'),
          Slider(
            value: _battCapacityMah,
            min: 100.0,
            max: 20000.0,
            divisions: 199,
            label: '${_battCapacityMah.round()} mAh',
            onChanged: (v) => setState(() => _battCapacityMah = v),
          ),

          Text('Low-Battery Alert Threshold: ${_battLowPct.round()}%'),
          Slider(
            value: _battLowPct,
            min: 5.0,
            max: 50.0,
            divisions: 45,
            label: '${_battLowPct.round()}%',
            onChanged: (v) => setState(() => _battLowPct = v),
          ),

          const SizedBox(height: 16),
          SizedBox(
            width: double.infinity,
            child: FilledButton.icon(
              icon: const Icon(Icons.tune),
              label: Text(_saving
                  ? 'Applying...'
                  : 'Apply Configuration to W.A.S.T.E. Node'),
              onPressed: _saving
                  ? null
                  : () async {
                      final parsedFull =
                          double.tryParse(_fullCmCtrl.text.trim());
                      final parsedEmpty =
                          double.tryParse(_emptyCmCtrl.text.trim());
                      if (parsedFull == null ||
                          parsedFull < 1.1 ||
                          parsedFull > 400.0 ||
                          parsedEmpty == null ||
                          parsedEmpty < 1.1 ||
                          parsedEmpty > 400.0 ||
                          parsedFull >= parsedEmpty) {
                        ScaffoldMessenger.of(context).showSnackBar(
                          const SnackBar(
                            content: Text(
                              'Distances must be 1.1–400.0 cm with Full < Empty.',
                            ),
                            backgroundColor: Colors.redAccent,
                          ),
                        );
                        return;
                      }
                      setState(() => _saving = true);
                      final cfg = widget.service.binConfig.copyWith(
                        fullCm: double.parse(parsedFull.toStringAsFixed(1)),
                        emptyCm: double.parse(parsedEmpty.toStringAsFixed(1)),
                        periodicIntervalS: (_periodicMinutes.round() * 60),
                        oledSleepTimeoutS: _oledSleepSeconds.round(),
                        oledUiMode: _oledUiMode,
                        holdOpenS: _holdOpenSeconds.round(),
                        battCapacityMah: _battCapacityMah.round(),
                        battLowPct: _battLowPct.round(),
                      );
                      final ok = await widget.service.updateBinConfig(cfg);
                      if (!context.mounted) return;
                      setState(() => _saving = false);
                      if (ok) {
                        Navigator.pop(context);
                      } else {
                        ScaffoldMessenger.of(context).showSnackBar(
                          SnackBar(
                            content: Text(
                              'Configuration failed: ${widget.service.statusMessage}',
                            ),
                            backgroundColor: Colors.redAccent,
                          ),
                        );
                      }
                    },
            ),
          ),
        ],
      ),
    );
  }
}
