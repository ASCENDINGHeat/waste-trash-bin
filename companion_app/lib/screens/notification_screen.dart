import '../lib.dart';

class _AlertItem {
  final String deviceId;
  final String title;
  final String subtitle;
  final IconData icon;
  final Color color;
  final DateTime timestamp;
  final bool isCritical;

  const _AlertItem({
    required this.deviceId,
    required this.title,
    required this.subtitle,
    required this.icon,
    required this.color,
    required this.timestamp,
    this.isCritical = false,
  });
}

class NotificationPage extends StatelessWidget {
  const NotificationPage({super.key, required this.service});

  final WasteConnectionService service;

  String _formatTimestamp(DateTime dt) {
    final h = dt.hour.toString().padLeft(2, '0');
    final m = dt.minute.toString().padLeft(2, '0');
    final d = dt.day.toString().padLeft(2, '0');
    final mo = dt.month.toString().padLeft(2, '0');
    return '${dt.year}-$mo-$d $h:$m';
  }

  List<_AlertItem> _collectAlerts() {
    final items = <_AlertItem>[];
    for (final d in service.devices) {
      final t = d.latestTelemetry;
      if (t != null && (t.fullAlert || t.fillPercent >= 95)) {
        items.add(_AlertItem(
          deviceId: d.deviceId,
          title: '${d.displayName} — Bin Full (${t.fillPercent}%)',
          subtitle:
              'Headspace ${t.distanceCm.toStringAsFixed(1)} cm. Empty receptacle to clear alert.',
          icon: Icons.warning_amber_rounded,
          color: Colors.redAccent,
          timestamp: t.timestamp,
          isCritical: true,
        ));
      }
      if (t != null && t.batteryPresent && t.batteryLow) {
        items.add(_AlertItem(
          deviceId: d.deviceId,
          title: '${d.displayName} — Low Battery (${t.batteryPct}%)',
          subtitle:
              '${t.batteryV.toStringAsFixed(2)} V • Recharge battery soon.',
          icon: Icons.battery_alert,
          color: Colors.orangeAccent,
          timestamp: t.timestamp,
          isCritical: true,
        ));
      }
      if (!d.isOnline()) {
        items.add(_AlertItem(
          deviceId: d.deviceId,
          title: '${d.displayName} — Offline',
          subtitle: 'No active LAN, MQTT, or BLE connection.',
          icon: Icons.portable_wifi_off,
          color: Colors.amberAccent,
          timestamp: t?.timestamp ?? DateTime.now(),
        ));
      }
    }
    items.sort((a, b) => b.timestamp.compareTo(a.timestamp));
    return items;
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('Notifications')),
      body: ListenableBuilder(
        listenable: service,
        builder: (context, _) {
          final alerts = _collectAlerts();
          if (alerts.isEmpty) {
            return const Center(
              child: Padding(
                padding: EdgeInsets.all(24),
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    Icon(
                      Icons.notifications_none,
                      size: 48,
                      color: Colors.white38,
                    ),
                    SizedBox(height: 12),
                    Text(
                      'All bins are healthy',
                      style:
                          TextStyle(fontSize: 16, fontWeight: FontWeight.w600),
                    ),
                    SizedBox(height: 4),
                    Text(
                      'Full-bin alerts, low-battery warnings, and offline notices will appear here.',
                      textAlign: TextAlign.center,
                      style: TextStyle(fontSize: 13, color: Colors.white60),
                    ),
                  ],
                ),
              ),
            );
          }

          return ListView.separated(
            padding: const EdgeInsets.symmetric(vertical: 8),
            itemCount: alerts.length,
            separatorBuilder: (_, __) => const Divider(
              height: 1,
              indent: 16,
              endIndent: 16,
            ),
            itemBuilder: (context, index) {
              final item = alerts[index];
              return ListTile(
                leading: CircleAvatar(
                  backgroundColor: item.color.withValues(alpha: 0.16),
                  child: Icon(item.icon, color: item.color, size: 20),
                ),
                title: Text(
                  item.title,
                  style: const TextStyle(fontWeight: FontWeight.w600),
                ),
                subtitle: Text(
                  '${item.subtitle}\n${_formatTimestamp(item.timestamp)}',
                ),
                isThreeLine: true,
                trailing: item.isCritical
                    ? _buildBadge('ALERT', item.color)
                    : const Icon(Icons.chevron_right, size: 18),
                onTap: () async {
                  await service.selectActiveDevice(item.deviceId);
                  if (!context.mounted) return;
                  showModalBottomSheet(
                    context: context,
                    isScrollControlled: true,
                    useSafeArea: true,
                    shape: const RoundedRectangleBorder(
                      borderRadius:
                          BorderRadius.vertical(top: Radius.circular(20)),
                    ),
                    builder: (ctx) => DraggableScrollableSheet(
                      initialChildSize: 0.86,
                      minChildSize: 0.45,
                      maxChildSize: 0.95,
                      expand: false,
                      builder: (ctx, scrollController) => Material(
                        clipBehavior: Clip.antiAlias,
                        color: Theme.of(context).colorScheme.surface,
                        shape: const RoundedRectangleBorder(
                          borderRadius:
                              BorderRadius.vertical(top: Radius.circular(20)),
                        ),
                        child: DeviceScreen(
                          service: service,
                          scrollController: scrollController,
                        ),
                      ),
                    ),
                  );
                },
              );
            },
          );
        },
      ),
    );
  }

  Widget _buildBadge(String label, Color color) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 2),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.16),
        borderRadius: BorderRadius.circular(20),
        border: Border.all(color: color.withValues(alpha: 0.6)),
      ),
      child: Text(
        label,
        style: TextStyle(
          fontSize: 10,
          fontWeight: FontWeight.bold,
          color: color,
        ),
      ),
    );
  }
}
