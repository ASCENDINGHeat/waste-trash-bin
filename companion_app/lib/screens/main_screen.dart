import '../lib.dart';

class MainPage extends StatefulWidget {
  const MainPage({super.key, required this.service});

  final WasteConnectionService service;

  @override
  State<MainPage> createState() => _MainPageState();
}

class _MainPageState extends State<MainPage> {
  bool _isGrid = false;

  String _greeting() {
    final hour = DateTime.now().hour;
    if (hour < 12) return 'Good Morning';
    if (hour < 18) return 'Good Afternoon';
    return 'Good Evening';
  }

  Color _fillColor(int pct) {
    if (pct >= 85) return Colors.redAccent;
    if (pct >= 50) return Colors.amberAccent;
    return Colors.tealAccent;
  }

  String _transportLabel(WasteDeviceSession d, WasteConnectionService svc) {
    final mode = d.resolveTransportMode(mqttBrokerConnected: svc.isMqttConnected);
    switch (mode) {
      case TransportMode.lan:
        return 'LAN';
      case TransportMode.mqtt:
        return 'MQTT';
      case TransportMode.ble:
        return 'BLE';
      case TransportMode.disconnected:
        return 'Offline';
    }
  }

  @override
  Widget build(BuildContext context) {
    final service = widget.service;
    final cs = Theme.of(context).colorScheme;

    return ListenableBuilder(
      listenable: service,
      builder: (context, _) {
        return ListView(
          padding: const EdgeInsets.fromLTRB(16, 12, 16, 88),
          children: [
            Card(
              color: cs.surfaceContainer,
              child: Padding(
                padding: const EdgeInsets.all(16),
                child: Column(
                  children: [
                    Text(
                      _greeting(),
                      style: TextStyle(
                        fontSize: 20,
                        fontWeight: FontWeight.bold,
                        color: cs.onSurface,
                      ),
                    ),
                    const SizedBox(height: 4),
                    Text(
                      service.statusMessage,
                      textAlign: TextAlign.center,
                      maxLines: 2,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontSize: 12,
                        color: cs.onSurfaceVariant,
                      ),
                    ),
                    const SizedBox(height: 12),
                    Wrap(
                      alignment: WrapAlignment.center,
                      spacing: 8,
                      runSpacing: 8,
                      children: [
                        StatusChip(
                          label: 'Ready',
                          count: service.totalEmptyBin,
                          background: cs.secondaryContainer,
                          foreground: cs.onSecondaryContainer,
                        ),
                        StatusChip(
                          label: 'Full',
                          count: service.totalFullBin,
                          background: Colors.amber.withValues(alpha: 0.22),
                          foreground: Colors.amberAccent,
                        ),
                        StatusChip(
                          label: 'Offline',
                          count: service.totalOffBin,
                          background: cs.errorContainer,
                          foreground: cs.onErrorContainer,
                        ),
                      ],
                    ),
                  ],
                ),
              ),
            ),
            Padding(
              padding: const EdgeInsets.fromLTRB(4, 20, 4, 8),
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.center,
                children: [
                  const Expanded(
                    child: Text(
                      'Smart Bins',
                      style:
                          TextStyle(fontSize: 18, fontWeight: FontWeight.bold),
                    ),
                  ),
                  SegmentedButton<bool>(
                    showSelectedIcon: false,
                    style: const ButtonStyle(
                      visualDensity:
                          VisualDensity(horizontal: -4, vertical: -2),
                      tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                      padding: WidgetStatePropertyAll(
                        EdgeInsets.symmetric(horizontal: 10),
                      ),
                    ),
                    segments: const [
                      ButtonSegment(
                        value: false,
                        icon: Icon(Icons.view_list, size: 17),
                        tooltip: 'Show as list',
                      ),
                      ButtonSegment(
                        value: true,
                        icon: Icon(Icons.grid_view, size: 17),
                        tooltip: 'Show as grid',
                      ),
                    ],
                    selected: {_isGrid},
                    onSelectionChanged: (selection) {
                      setState(() => _isGrid = selection.first);
                    },
                  ),
                ],
              ),
            ),
            const Divider(height: 1),
            const SizedBox(height: 12),
            if (_isGrid) _buildGrid(service) else _buildList(service),
          ],
        );
      },
    );
  }

  Widget _buildList(WasteConnectionService service) {
    return Column(
      children: [
        for (final d in service.devices) ...[
          _buildListItem(service, d),
          const SizedBox(height: 8),
        ],
      ],
    );
  }

  Widget _buildGrid(WasteConnectionService service) {
    final cs = Theme.of(context).colorScheme;
    return GridView.builder(
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      itemCount: service.devices.length,
      gridDelegate: const SliverGridDelegateWithFixedCrossAxisCount(
        crossAxisCount: 2,
        mainAxisSpacing: 10,
        crossAxisSpacing: 10,
        childAspectRatio: 1.12,
      ),
      itemBuilder: (context, index) {
        final d = service.devices[index];
        final t = d.latestTelemetry;
        final fillPct = t?.fillPercent ?? 0;
        final online = d.isOnline();
        final fillColor = _fillColor(fillPct);
        final transport = _transportLabel(d, service);

        return InkWell(
          borderRadius: BorderRadius.circular(14),
          onTap: () => _selectAndOpen(service, d),
          child: Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: cs.surface,
              borderRadius: BorderRadius.circular(14),
              border: Border.all(
                color: (t?.fullAlert ?? false)
                    ? Colors.redAccent.withValues(alpha: 0.7)
                    : Colors.white12,
              ),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisAlignment: MainAxisAlignment.spaceBetween,
              children: [
                Row(
                  children: [
                    Icon(
                      Icons.delete_outline,
                      size: 18,
                      color: online ? cs.primary : Colors.white38,
                    ),
                    const SizedBox(width: 6),
                    Expanded(
                      child: Text(
                        d.displayName,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontWeight: FontWeight.w600,
                          fontSize: 13,
                        ),
                      ),
                    ),
                  ],
                ),
                Row(
                  crossAxisAlignment: CrossAxisAlignment.baseline,
                  textBaseline: TextBaseline.alphabetic,
                  children: [
                    Text(
                      '$fillPct%',
                      style: TextStyle(
                        fontSize: 28,
                        fontWeight: FontWeight.w800,
                        color: fillColor,
                      ),
                    ),
                    const SizedBox(width: 6),
                    Text(
                      'full',
                      style: TextStyle(
                        fontSize: 11,
                        color: cs.onSurfaceVariant,
                      ),
                    ),
                  ],
                ),
                Row(
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [
                    Text(
                      transport,
                      style: TextStyle(
                        fontSize: 11,
                        fontWeight: FontWeight.w600,
                        color: online ? Colors.tealAccent : Colors.white54,
                      ),
                    ),
                    if (t != null && t.batteryPresent)
                      _buildBatteryInline(t),
                  ],
                ),
              ],
            ),
          ),
        );
      },
    );
  }

  Widget _buildListItem(WasteConnectionService service, WasteDeviceSession d) {
    final cs = Theme.of(context).colorScheme;
    final t = d.latestTelemetry;
    final fillPct = t?.fillPercent ?? 0;
    final online = d.isOnline();
    final transport = _transportLabel(d, service);
    final fillColor = _fillColor(fillPct);

    return ListTile(
      onTap: () => _selectAndOpen(service, d),
      tileColor: cs.surface,
      shape: RoundedRectangleBorder(
        borderRadius: const BorderRadius.all(Radius.circular(12)),
        side: BorderSide(
          color: (t?.fullAlert ?? false)
              ? Colors.redAccent.withValues(alpha: 0.7)
              : Colors.white12,
        ),
      ),
      leading: CircleAvatar(
        backgroundColor: (online ? cs.primary : Colors.white24)
            .withValues(alpha: 0.16),
        child: Icon(
          Icons.delete_outline,
          color: online ? cs.primary : Colors.white54,
        ),
      ),
      title: Text(
        d.displayName,
        maxLines: 1,
        overflow: TextOverflow.ellipsis,
        style: const TextStyle(fontWeight: FontWeight.w600),
      ),
      subtitle: Row(
        children: [
          Text(
            online ? 'Connected ($transport)' : 'Offline',
            style: TextStyle(
              fontSize: 12,
              color: online ? Colors.tealAccent : Colors.white54,
            ),
          ),
          if (t != null && t.batteryPresent) ...[
            const Text(' • ', style: TextStyle(color: Colors.white38)),
            _buildBatteryInline(t),
          ],
        ],
      ),
      trailing: Column(
        mainAxisSize: MainAxisSize.min,
        mainAxisAlignment: MainAxisAlignment.center,
        crossAxisAlignment: CrossAxisAlignment.end,
        children: [
          Text(
            '$fillPct%',
            style: TextStyle(
              fontSize: 22,
              fontWeight: FontWeight.bold,
              color: fillColor,
            ),
          ),
          Text(
            (t?.fullAlert ?? false) ? 'FULL' : 'Fill',
            style: Theme.of(context).textTheme.bodySmall?.copyWith(
                  color: (t?.fullAlert ?? false)
                      ? Colors.redAccent
                      : cs.onSurfaceVariant,
                  fontWeight: (t?.fullAlert ?? false)
                      ? FontWeight.bold
                      : FontWeight.normal,
                ),
          ),
        ],
      ),
    );
  }

  Widget _buildBatteryInline(WasteTelemetry t) {
    final Color battColor = t.batteryLow
        ? Colors.redAccent
        : (t.batteryCharging ? Colors.lightGreenAccent : Colors.tealAccent);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Icon(
          t.batteryCharging
              ? Icons.battery_charging_full
              : _convertBatteryPercentageToIcon(t.batteryPct),
          color: battColor,
          size: 16,
        ),
        const SizedBox(width: 2),
        Text(
          '${t.batteryPct}%',
          style: TextStyle(
            fontSize: 11.5,
            fontWeight: FontWeight.w600,
            color: battColor,
          ),
        ),
      ],
    );
  }

  Future<void> _selectAndOpen(
    WasteConnectionService service,
    WasteDeviceSession device,
  ) async {
    await service.selectActiveDevice(device.deviceId);
    if (!mounted) return;

    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      enableDrag: true,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(20)),
      ),
      builder: (ctx) => DraggableScrollableSheet(
        initialChildSize: 0.86,
        minChildSize: 0.45,
        maxChildSize: 0.95,
        expand: false,
        snap: true,
        snapSizes: const [0.6, 0.95],
        builder: (ctx, scrollController) => Material(
          clipBehavior: Clip.antiAlias,
          color: Theme.of(context).colorScheme.surface,
          shape: const RoundedRectangleBorder(
            borderRadius: BorderRadius.vertical(top: Radius.circular(20)),
          ),
          child: DeviceScreen(
            service: service,
            scrollController: scrollController,
          ),
        ),
      ),
    );
  }

  IconData _convertBatteryPercentageToIcon(int percentage) =>
      switch (percentage) {
        >= 90 => Icons.battery_full,
        >= 80 => Icons.battery_6_bar,
        >= 65 => Icons.battery_5_bar,
        >= 50 => Icons.battery_4_bar,
        >= 35 => Icons.battery_3_bar,
        >= 25 => Icons.battery_2_bar,
        >= 10 => Icons.battery_1_bar,
        >= 0 => Icons.battery_0_bar,
        _ => Icons.battery_unknown,
      };
}

class StatusChip extends StatelessWidget {
  const StatusChip({
    super.key,
    required this.label,
    required this.count,
    required this.background,
    required this.foreground,
  });

  final String label;
  final int count;
  final Color background;
  final Color foreground;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
      decoration: BoxDecoration(
        color: background,
        borderRadius: BorderRadius.circular(10),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Container(
            width: 6,
            height: 6,
            decoration:
                BoxDecoration(color: foreground, shape: BoxShape.circle),
          ),
          const SizedBox(width: 6),
          Text(
            '$label • $count',
            style: TextStyle(
              fontSize: 11.5,
              fontWeight: FontWeight.w600,
              color: foreground,
            ),
          ),
        ],
      ),
    );
  }
}
