import '../lib.dart';

class SettingsPage extends StatefulWidget {
  const SettingsPage({super.key, required this.service});

  final WasteConnectionService service;

  @override
  State<SettingsPage> createState() => _SettingsPageState();
}

class _SettingsPageState extends State<SettingsPage> {
  Future<void> _showAddDeviceDialog() async {
    final idCtrl = TextEditingController();
    final aliasCtrl = TextEditingController();
    final hostCtrl = TextEditingController();
    final portCtrl = TextEditingController(text: '80');

    final added = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Register W.A.S.T.E. Node'),
        content: SingleChildScrollView(
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              TextField(
                controller: idCtrl,
                decoration: const InputDecoration(
                  labelText: 'Device ID',
                  hintText: 'smartbin_s3_a1b2c3',
                ),
              ),
              const SizedBox(height: 8),
              TextField(
                controller: aliasCtrl,
                decoration: const InputDecoration(
                  labelText: 'Alias (Optional)',
                  hintText: 'Kitchen',
                ),
              ),
              const SizedBox(height: 8),
              TextField(
                controller: hostCtrl,
                decoration: const InputDecoration(
                  labelText: 'LAN IP or .local (Optional)',
                  hintText: '192.168.1.50',
                ),
              ),
              const SizedBox(height: 8),
              TextField(
                controller: portCtrl,
                keyboardType: TextInputType.number,
                decoration: const InputDecoration(
                  labelText: 'LAN Port',
                  hintText: '80',
                ),
              ),
            ],
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(ctx, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(ctx, true),
            child: const Text('Add'),
          ),
        ],
      ),
    );

    final id = idCtrl.text.trim();
    final alias = aliasCtrl.text.trim();
    final host = hostCtrl.text.trim();
    final port = int.tryParse(portCtrl.text.trim()) ?? 80;

    idCtrl.dispose();
    aliasCtrl.dispose();
    hostCtrl.dispose();
    portCtrl.dispose();

    if (added == true && id.isNotEmpty) {
      await widget.service.registerDevice(
        deviceId: id,
        alias: alias,
        lanHost: host.isNotEmpty ? host : null,
        lanPort: port,
        makeActive: true,
      );
      if (host.isNotEmpty) {
        await widget.service.connectLan(host: host, port: port, deviceId: id);
      }
    }
  }

  Future<void> _showRenameDialog(WasteDeviceSession device) async {
    final aliasCtrl = TextEditingController(text: device.alias);
    final saved = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: Text('Rename ${device.deviceId}'),
        content: TextField(
          controller: aliasCtrl,
          decoration: const InputDecoration(
            labelText: 'Display Alias',
            hintText: 'Kitchen Bin',
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(ctx, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(ctx, true),
            child: const Text('Save'),
          ),
        ],
      ),
    );
    final nextAlias = aliasCtrl.text.trim();
    aliasCtrl.dispose();
    if (saved == true) {
      await widget.service.setDeviceAlias(device.deviceId, nextAlias);
    }
  }

  @override
  Widget build(BuildContext context) {
    final svc = widget.service;
    final cs = Theme.of(context).colorScheme;

    return Scaffold(
      appBar: AppBar(title: const Text('Settings')),
      body: ListenableBuilder(
        listenable: svc,
        builder: (context, _) {
          return ListView(
            children: [
              const Padding(
                padding: EdgeInsets.fromLTRB(16, 16, 16, 8),
                child: Text(
                  'Connectivity & Provisioning',
                  style: TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.bold,
                    color: Colors.tealAccent,
                  ),
                ),
              ),
              ListTile(
                leading: Icon(Icons.settings_input_antenna, color: cs.primary),
                title: const Text('Tri-Mode Connectivity & BLE Setup'),
                subtitle: Text(
                  'MQTT: ${svc.mqttBrokerUri}\nFilter: ${svc.mqttDeviceFilter.isEmpty ? 'Auto-discover (smartbin/+)' : svc.mqttDeviceFilter}',
                ),
                isThreeLine: true,
                trailing: const Icon(Icons.chevron_right),
                onTap: () {
                  showModalBottomSheet(
                    context: context,
                    isScrollControlled: true,
                    useSafeArea: true,
                    builder: (_) => BleProvisionSheet(service: svc),
                  );
                },
              ),
              const Divider(height: 1),
              ListTile(
                leading: Icon(Icons.add_box_outlined, color: cs.primary),
                title: const Text('Register Node Manually'),
                subtitle: const Text('Add a bin by device ID, alias, and LAN IP'),
                trailing: const Icon(Icons.chevron_right),
                onTap: _showAddDeviceDialog,
              ),
              const Divider(height: 1),
              const Padding(
                padding: EdgeInsets.fromLTRB(16, 20, 16, 8),
                child: Text(
                  'Registered Smart Bins',
                  style: TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.bold,
                    color: Colors.tealAccent,
                  ),
                ),
              ),
              for (final d in svc.devices)
                ListTile(
                  leading: Icon(
                    Icons.delete_outline,
                    color: d.isOnline() ? cs.primary : Colors.white38,
                  ),
                  title: Text(d.displayName),
                  subtitle: Text(
                    d.lanHost.isNotEmpty
                        ? '${d.deviceId} • ${d.lanHost}:${d.lanPort}'
                        : d.deviceId,
                  ),
                  trailing: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      IconButton(
                        tooltip: 'Rename',
                        icon: const Icon(Icons.edit_outlined, size: 20),
                        onPressed: () => _showRenameDialog(d),
                      ),
                      if (svc.devices.length > 1)
                        IconButton(
                          tooltip: 'Remove',
                          icon: const Icon(
                            Icons.delete_forever_outlined,
                            size: 20,
                            color: Colors.redAccent,
                          ),
                          onPressed: () => svc.removeDevice(d.deviceId),
                        ),
                    ],
                  ),
                ),
              const Divider(height: 1),
              const Padding(
                padding: EdgeInsets.fromLTRB(16, 20, 16, 8),
                child: Text(
                  'Data & Storage',
                  style: TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.bold,
                    color: Colors.tealAccent,
                  ),
                ),
              ),
              ListTile(
                leading: const Icon(
                  Icons.cleaning_services_outlined,
                  color: Colors.orangeAccent,
                ),
                title: const Text('Clear Active Device History'),
                subtitle: Text(
                  '${svc.activeDevice.displayName}: ${svc.history.length} saved telemetry points',
                ),
                onTap: () async {
                  await svc.clearHistory();
                  if (!context.mounted) return;
                  ScaffoldMessenger.of(context).showSnackBar(
                    const SnackBar(
                      content: Text('Cleared local telemetry history'),
                    ),
                  );
                },
              ),
            ],
          );
        },
      ),
    );
  }
}
