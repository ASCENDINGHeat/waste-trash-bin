import 'package:google_fonts/google_fonts.dart';

import 'lib.dart';

void main() async {
  WidgetsFlutterBinding.ensureInitialized();
  final connectionService = WasteConnectionService();
  await connectionService.init();
  runApp(WasteCompanionApp(service: connectionService));
}

class WasteCompanionApp extends StatelessWidget {
  final WasteConnectionService service;

  const WasteCompanionApp({super.key, required this.service});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'W.A.S.T.E.',
      debugShowCheckedModeBanner: false,
      themeMode: ThemeMode.dark,
      darkTheme: ThemeData(
        useMaterial3: true,
        brightness: Brightness.dark,
        colorScheme: ColorScheme.fromSeed(
          seedColor: Colors.tealAccent,
          brightness: Brightness.dark,
          surface: const Color(0xFF0E1318),
        ),
        scaffoldBackgroundColor: const Color(0xFF090D11),
        textTheme: GoogleFonts.poppinsTextTheme(
          ThemeData(brightness: Brightness.dark).textTheme,
        ),
      ),
      home: MainShell(service: service),
    );
  }
}

class MainShell extends StatefulWidget {
  const MainShell({super.key, required this.service});

  final WasteConnectionService service;

  @override
  State<MainShell> createState() => _MainShellState();
}

class _MainShellState extends State<MainShell> {
  int _activeAlertCount(WasteConnectionService svc) {
    int count = 0;
    for (final d in svc.devices) {
      final t = d.latestTelemetry;
      if (t != null && (t.fullAlert || t.fillPercent >= 95)) count++;
      if (t != null && t.batteryPresent && t.batteryLow) count++;
    }
    return count;
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: widget.service,
      builder: (context, _) {
        final alertCount = _activeAlertCount(widget.service);
        return Scaffold(
          appBar: AppBar(
            backgroundColor: Colors.transparent,
            title: const Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  'W.A.S.T.E.',
                  style: TextStyle(
                    fontWeight: FontWeight.w900,
                    letterSpacing: 1.8,
                    fontSize: 20,
                  ),
                ),
                Text(
                  'Smart Receptacle Dashboard',
                  style: TextStyle(
                    fontSize: 10,
                    color: Colors.white60,
                  ),
                ),
              ],
            ),
            actions: [
              IconButton(
                tooltip: 'Notifications',
                icon: Badge(
                  isLabelVisible: alertCount > 0,
                  label: Text('$alertCount'),
                  child: const Icon(Icons.notifications_outlined),
                ),
                onPressed: () => Navigator.of(context).push(
                  MaterialPageRoute(
                    builder: (_) => NotificationPage(service: widget.service),
                  ),
                ),
              ),
              IconButton(
                tooltip: 'Settings',
                icon: const Icon(Icons.settings_outlined),
                onPressed: () => Navigator.of(context).push(
                  MaterialPageRoute(
                    builder: (_) => SettingsPage(service: widget.service),
                  ),
                ),
              ),
            ],
          ),
          body: MainPage(service: widget.service),
          floatingActionButton: FloatingActionButton.extended(
            key: const Key('add_device_fab'),
            onPressed: _showAddDeviceSheet,
            tooltip: 'Connections (LAN, MQTT, BLE)',
            icon: const Icon(Icons.settings_input_antenna),
            label: const Text('Connect'),
          ),
        );
      },
    );
  }

  void _showAddDeviceSheet() {
    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      builder: (_) => BleProvisionSheet(service: widget.service),
    );
  }
}
