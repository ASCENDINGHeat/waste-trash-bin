import '../lib.dart';

class DeviceScreen extends StatefulWidget {
  const DeviceScreen({
    super.key,
    required this.service,
    required this.scrollController,
  });

  final WasteConnectionService service;
  final ScrollController scrollController;

  @override
  State<DeviceScreen> createState() => _DeviceScreenState();
}

class _DeviceScreenState extends State<DeviceScreen> {
  Color _fillColor(int pct) {
    if (pct >= 85) return Colors.redAccent;
    if (pct >= 50) return Colors.amberAccent;
    return Colors.tealAccent;
  }

  String _formatUptime(int seconds) {
    final h = seconds ~/ 3600;
    final m = (seconds % 3600) ~/ 60;
    final s = seconds % 60;
    if (h > 0) return '${h}h ${m}m';
    if (m > 0) return '${m}m ${s}s';
    return '${s}s';
  }

  void _openConnectivitySheet() {
    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      builder: (_) => BleProvisionSheet(service: widget.service),
    );
  }

  void _openAnimationSheet() {
    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      builder: (_) => AnimationUploadSheet(service: widget.service),
    );
  }

  void _openCalibrationSheet() {
    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      builder: (_) => CalibrationSheet(service: widget.service),
    );
  }

  Widget _buildTransportBadge(WasteConnectionService svc) {
    final mode = svc.transportMode;
    final String label;
    final Color color;

    switch (mode) {
      case TransportMode.lan:
        label = 'LAN (Local)';
        color = const Color(0xFF00E676);
        break;
      case TransportMode.mqtt:
        label = 'Cloud (MQTT)';
        color = Colors.tealAccent;
        break;
      case TransportMode.ble:
        label = 'BLE (Direct)';
        color = Colors.lightBlueAccent;
        break;
      case TransportMode.disconnected:
        label = 'SETUP';
        color = Colors.orangeAccent;
        break;
    }

    return GestureDetector(
      onTap: _openConnectivitySheet,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
        decoration: BoxDecoration(
          color: color.withValues(alpha: 0.16),
          borderRadius: BorderRadius.circular(20),
          border: Border.all(color: color.withValues(alpha: 0.6)),
        ),
        child: Text(
          label,
          style: TextStyle(
            fontSize: 11,
            fontWeight: FontWeight.bold,
            color: color,
          ),
        ),
      ),
    );
  }

  Widget _buildBatteryCard(WasteTelemetry t) {
    final Color battColor = t.batteryLow
        ? Colors.redAccent
        : (t.batteryCharging ? Colors.lightGreenAccent : Colors.tealAccent);
    final String stateText = t.batteryCharging
        ? 'Charging'
        : (t.batteryLow ? 'Low Battery' : 'Discharging');
    final String currentText = t.batteryMa < 0
        ? '+${t.batteryMa.abs().toStringAsFixed(0)} mA in'
        : '${t.batteryMa.toStringAsFixed(0)} mA draw';

    return Card(
      elevation: 0,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(16),
        side: BorderSide(
          color: t.batteryLow
              ? Colors.redAccent.withValues(alpha: 0.7)
              : Colors.white12,
        ),
      ),
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Row(
          children: [
            CircleAvatar(
              backgroundColor: battColor.withValues(alpha: 0.16),
              child: Icon(
                t.batteryCharging
                    ? Icons.battery_charging_full
                    : (t.batteryLow ? Icons.battery_alert : Icons.battery_std),
                color: battColor,
              ),
            ),
            const SizedBox(width: 12),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    'INA219 Battery • ${t.batteryPct}% ($stateText)',
                    style: const TextStyle(
                      fontWeight: FontWeight.w600,
                      fontSize: 13.5,
                    ),
                  ),
                  const SizedBox(height: 2),
                  Text(
                    '${t.batteryV.toStringAsFixed(2)} V • $currentText',
                    style: const TextStyle(fontSize: 12, color: Colors.white70),
                  ),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }

  Widget _buildMetricCard({
    required IconData icon,
    required String label,
    required String value,
    required String sub,
  }) {
    return Card(
      elevation: 0,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(16),
        side: const BorderSide(color: Colors.white12),
      ),
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Row(
              children: [
                Icon(icon, size: 16, color: Colors.tealAccent),
                const SizedBox(width: 6),
                Expanded(
                  child: Text(
                    label,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(fontSize: 12, color: Colors.white70),
                  ),
                ),
              ],
            ),
            Text(
              value,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w700),
            ),
            Text(
              sub,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontSize: 10.5, color: Colors.white54),
            ),
          ],
        ),
      ),
    );
  }

  Widget _buildHistoryCard(WasteConnectionService svc) {
    final hist = svc.history;
    final spots = <FlSpot>[];
    for (int i = 0; i < hist.length; i++) {
      spots.add(FlSpot(i.toDouble(), hist[i].fillPercent.toDouble()));
    }

    return Card(
      elevation: 0,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(16),
        side: const BorderSide(color: Colors.white12),
      ),
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                const Icon(Icons.show_chart,
                    size: 18, color: Colors.tealAccent),
                const SizedBox(width: 8),
                const Expanded(
                  child: Text(
                    'Fill-Level Trend',
                    style: TextStyle(fontWeight: FontWeight.w600, fontSize: 14),
                  ),
                ),
                if (hist.isNotEmpty)
                  TextButton(
                    onPressed: svc.clearHistory,
                    child: const Text('Clear'),
                  ),
              ],
            ),
            const SizedBox(height: 10),
            if (spots.length < 2)
              const Padding(
                padding: EdgeInsets.symmetric(vertical: 20),
                child: Center(
                  child: Text(
                    'Waiting for at least 2 telemetry samples...',
                    style: TextStyle(fontSize: 12, color: Colors.white54),
                  ),
                ),
              )
            else
              SizedBox(
                height: 150,
                child: LineChart(
                  LineChartData(
                    minY: 0,
                    maxY: 100,
                    gridData: const FlGridData(show: true),
                    titlesData: const FlTitlesData(
                      topTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false),
                      ),
                      rightTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false),
                      ),
                      bottomTitles: AxisTitles(
                        sideTitles: SideTitles(showTitles: false),
                      ),
                    ),
                    borderData: FlBorderData(show: false),
                    lineBarsData: [
                      LineChartBarData(
                        spots: spots,
                        isCurved: true,
                        color: Colors.tealAccent,
                        barWidth: 2.5,
                        dotData: const FlDotData(show: false),
                        belowBarData: BarAreaData(
                          show: true,
                          color: Colors.tealAccent.withValues(alpha: 0.14),
                        ),
                      ),
                    ],
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final svc = widget.service;
    final cs = Theme.of(context).colorScheme;

    return ListenableBuilder(
      listenable: svc,
      builder: (context, _) {
        final device = svc.activeDevice;
        final t = svc.latestTelemetry;
        final cfg = svc.binConfig;
        final fillPct = t?.fillPercent ?? 0;
        final distCm = t?.distanceCm ?? cfg.emptyCm;
        final lidState = (t?.lidState ?? 'closed').toUpperCase();
        final cycles = t?.openCycles ?? 0;
        final rssi = t?.wifiRssi ?? -127;
        final uptime = t?.uptimeS ?? 0;
        final fullAlert = (t?.fullAlert ?? false) || fillPct >= 95;
        final ringColor = _fillColor(fillPct);

        return ListView(
          controller: widget.scrollController,
          padding: const EdgeInsets.fromLTRB(16, 12, 16, 28),
          children: [
            Center(
              child: Container(
                width: 36,
                height: 4,
                margin: const EdgeInsets.only(bottom: 12),
                decoration: BoxDecoration(
                  color: cs.outlineVariant,
                  borderRadius: BorderRadius.circular(2),
                ),
              ),
            ),

            // Device Header & Quick Sheet Launchers
            Row(
              children: [
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        device.displayName,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontSize: 20,
                          fontWeight: FontWeight.bold,
                        ),
                      ),
                      const SizedBox(height: 2),
                      Text(
                        '${svc.activeDeviceId} • ${svc.statusMessage}',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontSize: 11.5,
                          color: Colors.white60,
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(width: 8),
                _buildTransportBadge(svc),
              ],
            ),
            const SizedBox(height: 10),

            // Quick Tools Row (OLED Animation, Calibration, Connections)
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: [
                ActionChip(
                  avatar: const Icon(Icons.movie_filter_outlined, size: 16),
                  label: const Text('OLED Animation'),
                  tooltip: 'OLED Animation (.wbin)',
                  onPressed: _openAnimationSheet,
                ),
                ActionChip(
                  avatar: const Icon(Icons.tune, size: 16),
                  label: const Text('Calibrate'),
                  tooltip: 'Sensor & Power Calibration',
                  onPressed: _openCalibrationSheet,
                ),
                ActionChip(
                  avatar: const Icon(Icons.settings_input_antenna, size: 16),
                  label: const Text('Connections'),
                  tooltip: 'Connections (LAN, MQTT, BLE)',
                  onPressed: _openConnectivitySheet,
                ),
              ],
            ),
            const SizedBox(height: 12),

            // Full-Bin Alert Banner
            if (fullAlert)
              Container(
                margin: const EdgeInsets.only(bottom: 12),
                padding: const EdgeInsets.all(12),
                decoration: BoxDecoration(
                  color: Colors.redAccent.withValues(alpha: 0.18),
                  borderRadius: BorderRadius.circular(14),
                  border: Border.all(color: Colors.redAccent, width: 1.5),
                ),
                child: Row(
                  children: [
                    const Icon(
                      Icons.warning_amber_rounded,
                      color: Colors.redAccent,
                      size: 26,
                    ),
                    const SizedBox(width: 10),
                    Expanded(
                      child: Text(
                        'BIN FULL ALERT — Capacity ≥ 95% (≤ ${cfg.fullCm.toStringAsFixed(0)} cm from sensor). Empty receptacle to clear alert.',
                        style: const TextStyle(
                          color: Colors.white,
                          fontWeight: FontWeight.w600,
                          fontSize: 12.5,
                        ),
                      ),
                    ),
                  ],
                ),
              ),

            // Main Fill Gauge & Remote Actuation Card
            Card(
              elevation: 0,
              shape: RoundedRectangleBorder(
                borderRadius: BorderRadius.circular(20),
                side: const BorderSide(color: Colors.white12),
              ),
              child: Padding(
                padding:
                    const EdgeInsets.symmetric(vertical: 20, horizontal: 16),
                child: Column(
                  children: [
                    SizedBox(
                      width: 176,
                      height: 176,
                      child: Stack(
                        alignment: Alignment.center,
                        children: [
                          SizedBox(
                            width: 176,
                            height: 176,
                            child: CircularProgressIndicator(
                              value: fillPct / 100.0,
                              strokeWidth: 13,
                              backgroundColor: Colors.white10,
                              valueColor:
                                  AlwaysStoppedAnimation<Color>(ringColor),
                              strokeCap: StrokeCap.round,
                            ),
                          ),
                          Column(
                            mainAxisSize: MainAxisSize.min,
                            children: [
                              Text(
                                '$fillPct%',
                                style: TextStyle(
                                  fontSize: 40,
                                  fontWeight: FontWeight.w900,
                                  color: ringColor,
                                ),
                              ),
                              Text(
                                '${distCm.toStringAsFixed(1)} cm headspace',
                                style: const TextStyle(
                                  fontSize: 12.5,
                                  color: Colors.white70,
                                ),
                              ),
                              const SizedBox(height: 6),
                              Container(
                                padding: const EdgeInsets.symmetric(
                                  horizontal: 10,
                                  vertical: 3,
                                ),
                                decoration: BoxDecoration(
                                  color: ringColor.withValues(alpha: 0.18),
                                  borderRadius: BorderRadius.circular(20),
                                ),
                                child: Text(
                                  'LID: $lidState',
                                  style: TextStyle(
                                    fontSize: 11,
                                    fontWeight: FontWeight.bold,
                                    color: ringColor,
                                  ),
                                ),
                              ),
                            ],
                          ),
                        ],
                      ),
                    ),
                    const SizedBox(height: 18),

                    // Remote Actuation Controls
                    Row(
                      children: [
                        Expanded(
                          child: FilledButton.icon(
                            key: const Key('open_lid_button'),
                            icon: const Icon(
                              Icons.sensor_door_outlined,
                              size: 18,
                            ),
                            label: Text('Open (${cfg.holdOpenS}s)'),
                            onPressed: () =>
                                svc.openLid(holdSeconds: cfg.holdOpenS),
                          ),
                        ),
                        const SizedBox(width: 8),
                        Expanded(
                          child: OutlinedButton.icon(
                            key: const Key('close_lid_button'),
                            icon: const Icon(Icons.door_front_door_outlined,
                                size: 18),
                            label: const Text('Close Lid'),
                            onPressed: svc.closeLid,
                          ),
                        ),
                      ],
                    ),
                    const SizedBox(height: 8),
                    SizedBox(
                      width: double.infinity,
                      child: FilledButton.tonalIcon(
                        key: const Key('measure_now_button'),
                        icon: const Icon(Icons.radar, size: 18),
                        label: const Text('Measure Now'),
                        onPressed: svc.triggerMeasureNow,
                      ),
                    ),
                  ],
                ),
              ),
            ),
            const SizedBox(height: 12),

            // Conditional INA219 Battery Card
            if (t != null && t.batteryPresent) ...[
              _buildBatteryCard(t),
              const SizedBox(height: 12),
            ],

            // 4 Telemetry Metric Cards (dynamic calibrated fullCm/emptyCm)
            GridView.count(
              crossAxisCount: 2,
              shrinkWrap: true,
              physics: const NeverScrollableScrollPhysics(),
              mainAxisSpacing: 10,
              crossAxisSpacing: 10,
              childAspectRatio: 1.72,
              children: [
                _buildMetricCard(
                  icon: Icons.straighten,
                  label: 'Ultrasonic Depth',
                  value: '${distCm.toStringAsFixed(1)} cm',
                  sub:
                      '${cfg.fullCm.toStringAsFixed(0)} cm Full • ${cfg.emptyCm.toStringAsFixed(0)} cm Empty',
                ),
                _buildMetricCard(
                  icon: Icons.autorenew,
                  label: 'Lifetime Lid Cycles',
                  value: '$cycles',
                  sub: 'Persisted in NVS Flash',
                ),
                _buildMetricCard(
                  icon: Icons.wifi,
                  label: 'Wi-Fi Signal (RSSI)',
                  value: rssi <= -120 ? 'BLE Mode' : '$rssi dBm',
                  sub: 'WIFI_PS_MAX_MODEM',
                ),
                _buildMetricCard(
                  icon: Icons.timer_outlined,
                  label: 'System Uptime',
                  value: _formatUptime(uptime),
                  sub: 'Trigger: ${t?.trigger ?? "idle"}',
                ),
              ],
            ),
            const SizedBox(height: 12),

            // Historical Fill-Level Trend Chart
            _buildHistoryCard(svc),
          ],
        );
      },
    );
  }
}
