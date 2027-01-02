import 'dart:io';
import 'dart:typed_data';

import 'package:file_selector/file_selector.dart';
import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import 'about.dart';
import 'ads.dart';
import 'face.dart';
import 'firmware.dart';
import 'gadget.dart';
import 'guide.dart';
import 'link.dart' show GadgetError;
import 'place.dart';
import 'seek.dart';
import 'setup.dart';

String _size(int bytes) => bytes < 1 << 20 ? '${(bytes / 1024).ceil()} KB' : '${(bytes / (1 << 20)).toStringAsFixed(1)} MB';

class HomePage extends StatelessWidget {
  const HomePage(this.gadget, {super.key});
  final Gadget gadget;

  void _open(BuildContext context, Widget page) =>
      Navigator.push(context, MaterialPageRoute<void>(builder: (_) => page));

  @override
  Widget build(BuildContext context) {
    final here = gadget.phase == Phase.ready;
    final state = gadget.state;
    final text = Theme.of(context).textTheme;
    final colors = Theme.of(context).colorScheme;
    final battery = state?.battery;

    final (headline, detail) = switch (gadget.phase) {
      Phase.bluetoothOff => ('Bluetooth is off', 'Turn it on to reach your gadget.'),
      Phase.away => ('Out of reach', 'It connects by itself when it is on and near you.'),
      _ when state!.locked => ('Locked', 'Nobody can use it until you unlock it here.'),
      _ when state.online && state.via == 'phone' => ('Online through this phone', 'Nod is a button press away.'),
      _ when state.online => ('Online on ${state.wifi}', 'Nod is a button press away.'),
      _ when state.via == 'none' => (
        'No internet',
        gadget.shareInternet ? 'Connecting…' : 'Turn on sharing below, or add a Wi-Fi network.',
      ),
      _ => ('Looking for Nod', 'The gadget has internet but Nod has not answered yet.'),
    };

    return NodScreen(
      bottom: const AdBar(),
      children: [
        Row(
          children: [
            Expanded(child: Text(gadget.name, style: text.titleLarge)),
            _Menu(gadget),
          ],
        ),
        const SizedBox(height: 20),
        if (gadget.demo) ...[
          Card(
            child: ListTile(
              title: const Text('This is an example'),
              subtitle: Text(
                gadget.phase == Phase.away
                    ? 'It is switched off now, and comes back by itself in less than a minute'
                    : 'Try everything. No gadget is connected, and nothing is sent',
              ),
              trailing: TextButton(onPressed: gadget.stopDemo, child: const Text('Close')),
            ),
          ),
          const SizedBox(height: 12),
        ],
        Center(
          child: GadgetFace(
            level: battery == null ? null : battery / 100,
            title: state?.ringing ?? false
                ? 'Here I am!'
                : battery == null
                ? '--'
                : '$battery%',
            subtitle: !here
                ? 'last seen'
                : state!.weakUsb
                ? 'weak USB power'
                : state.charging
                ? 'charging'
                : 'battery',
            active: here,
            alert: here && (state?.ringing ?? false),
          ),
        ),
        const SizedBox(height: 24),
        Text(headline, style: text.headlineSmall, textAlign: TextAlign.center),
        const SizedBox(height: 4),
        Text(
          detail,
          style: text.bodyLarge?.copyWith(color: colors.onSurfaceVariant),
          textAlign: TextAlign.center,
        ),
        const SizedBox(height: 24),
        if (here && state != null) ...[
          FilledButton.icon(
            onPressed: () => attempt(context, () => gadget.ring(!state.ringing)),
            icon: Icon(state.ringing ? Icons.notifications_off_outlined : Icons.notifications_active_outlined),
            label: Text(state.ringing ? 'Stop ringing' : 'Ring my gadget'),
          ),
          const SizedBox(height: 12),
          if (state.paired) ...[
            OutlinedButton.icon(
              onPressed: () => attempt(context, () => gadget.lock(!state.locked)),
              icon: Icon(state.locked ? Icons.lock_open_outlined : Icons.lock_outlined),
              label: Text(state.locked ? 'Unlock my gadget' : 'Lock my gadget'),
            ),
            const SizedBox(height: 12),
          ],
        ],
        if (here || gadget.place != null) ...[
          OutlinedButton.icon(
            onPressed: () => _open(context, SeekPage(gadget)),
            icon: const Icon(Icons.explore_outlined),
            label: const Text('Show me the way'),
          ),
          const SizedBox(height: 20),
        ],
        if (!here && gadget.place != null) LastPlaceCard(gadget.place!),
        Card(
          child: Column(
            children: [
              SwitchListTile(
                title: const Text('Share this phone’s internet'),
                subtitle: Text(
                  gadget.traffic == 0
                      ? 'The gadget uses it when this phone is near, and Wi-Fi when it is not'
                      : 'Used while this phone is near. ${_size(gadget.traffic)} so far',
                ),
                value: gadget.shareInternet,
                onChanged: (on) => attempt(context, () => gadget.setShareInternet(on)),
              ),
              if (here && gadget.shareInternet && !gadget.serverApproved)
                ListTile(
                  title: Text('Connect it to ${state?.serverAddress}?'),
                  subtitle: const Text('Allow this only if it is your Nod server'),
                  trailing: TextButton(
                    onPressed: () => attempt(context, () => gadget.approveServer(state!.server)),
                    child: const Text('Allow'),
                  ),
                ),
              SwitchListTile(
                title: const Text('Save its last location'),
                subtitle: const Text('Where this phone was when it lost the gadget. It stays on this phone'),
                value: gadget.savePlace,
                onChanged: (on) => _savePlace(context, on),
              ),
              if (Platform.isAndroid && !gadget.runsFreely)
                ListTile(
                  title: const Text('Let it run in the background'),
                  subtitle: const Text('Without this, Android may cut the gadget off when your screen is dark'),
                  trailing: TextButton(
                    onPressed: () => attempt(context, gadget.askToRunFreely),
                    child: const Text('Allow'),
                  ),
                ),
            ],
          ),
        ),
        if (here && state != null) ...[
          Card(
            child: Column(
              children: [
                ListTile(
                  title: const Text('Talk to'),
                  subtitle: Text(
                    state.agents.where((a) => a.id == state.agent).map((a) => a.name).firstOrNull ?? 'Nod',
                  ),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => _chooseAgent(context),
                ),
                _Level(
                  label: 'Volume',
                  icon: Icons.volume_up_outlined,
                  value: state.volume,
                  min: 0,
                  onChanged: (v) => attempt(context, () => gadget.set({'volume': v})),
                ),
                _Level(
                  label: 'Brightness',
                  icon: Icons.light_mode_outlined,
                  value: state.brightness,
                  min: 10,
                  onChanged: (v) => attempt(context, () => gadget.set({'brightness': v})),
                ),
                Padding(
                  padding: const EdgeInsets.fromLTRB(16, 8, 16, 16),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text('Screen off after', style: text.bodyLarge),
                      const SizedBox(height: 10),
                      SizedBox(
                        width: double.infinity,
                        child: SegmentedButton<int>(
                          showSelectedIcon: false,
                          segments: const [
                            ButtonSegment(value: 30, label: Text('30 s')),
                            ButtonSegment(value: 60, label: Text('1 min')),
                            ButtonSegment(value: 120, label: Text('2 min')),
                            ButtonSegment(value: 300, label: Text('5 min')),
                          ],
                          emptySelectionAllowed: true,
                          selected: {if (const [30, 60, 120, 300].contains(state.sleep)) state.sleep},
                          onSelectionChanged: (v) {
                            if (v.isNotEmpty) attempt(context, () => gadget.set({'sleep': v.first}));
                          },
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
          Card(
            child: Column(
              children: [
                ListTile(
                  title: const Text('Wi-Fi'),
                  subtitle: Text(
                    state.wifi.isNotEmpty
                        ? state.wifi
                        : state.via == 'phone'
                        ? 'Resting while this phone helps'
                        : 'Not connected',
                  ),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => _open(context, WifiPage(gadget)),
                ),
                ListTile(
                  title: const Text('Nod server'),
                  subtitle: Text(Uri.tryParse(state.server)?.host ?? state.server),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => _open(context, NodPage(gadget)),
                ),
                ListTile(
                  title: const Text('Firmware'),
                  subtitle: Text('Version ${state.firmware}'),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => _open(context, FirmwarePage(gadget)),
                ),
                ListTile(
                  title: const Text('Details'),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => _open(context, DetailsPage(gadget)),
                ),
              ],
            ),
          ),
        ],
        Card(
          child: Column(
            children: [
              ListTile(
                title: const Text('Guide'),
                subtitle: const Text('Set it up, use it, and fix problems'),
                trailing: const Icon(Icons.chevron_right),
                onTap: () => _open(context, const GuidePage()),
              ),
              ListTile(
                title: const Text('About'),
                subtitle: const Text('App version $appVersion'),
                trailing: const Icon(Icons.chevron_right),
                onTap: () => _open(context, AboutPage(gadget)),
              ),
            ],
          ),
        ),
      ],
    );
  }

  // Google Play requires this text before Android asks for the permission.
  Future<void> _savePlace(BuildContext context, bool on) async {
    if (on && !await mayLocate()) {
      if (!context.mounted) return;
      final sure = await showDialog<bool>(context: context, builder: (_) => const LocationNotice());
      if (sure != true) return;
    }
    if (context.mounted) await attempt(context, () => gadget.setSavePlace(on));
  }

  Future<void> _chooseAgent(BuildContext context) async {
    final state = gadget.state!;
    final id = await showModalBottomSheet<String>(
      context: context,
      showDragHandle: true,
      isScrollControlled: true,
      builder: (context) => SafeArea(
        child: RadioGroup<String>(
          groupValue: state.agent,
          onChanged: (id) => Navigator.pop(context, id),
          child: ListView(
            shrinkWrap: true,
            children: [
              for (final agent in state.agents)
                RadioListTile(
                  value: agent.id,
                  title: Text(agent.name),
                  subtitle: agent.job.isEmpty ? null : Text(agent.job),
                ),
            ],
          ),
        ),
      ),
    );
    if (id != null && context.mounted) await attempt(context, () => gadget.set({'agent': id}));
  }
}

/// Where the gadget was lost, while it is out of reach.
class LastPlaceCard extends StatelessWidget {
  const LastPlaceCard(this.place, {super.key});
  final Place place;

  @override
  Widget build(BuildContext context) {
    final day = MaterialLocalizations.of(context).formatMediumDate(place.time);
    final time = TimeOfDay.fromDateTime(place.time).format(context);
    return Card(
      child: ListTile(
        leading: const Icon(Icons.location_on_outlined),
        title: const Text('Last location'),
        subtitle: Text('$day, $time. Within ${place.accuracy.ceil()} m'),
        trailing: TextButton(
          onPressed: () => attempt(context, () async {
            if (!await launchUrl(place.map, mode: LaunchMode.externalApplication)) {
              throw GadgetError('No map app was found on this phone.');
            }
          }),
          child: const Text('Open map'),
        ),
      ),
    );
  }
}

/// A slider that follows the finger and sends the value on release.
class _Level extends StatefulWidget {
  const _Level({required this.label, required this.icon, required this.value, required this.min, required this.onChanged});
  final String label;
  final IconData icon;
  final int value, min;
  final void Function(int) onChanged;
  @override
  State<_Level> createState() => _LevelState();
}

class _LevelState extends State<_Level> {
  double? _dragging;
  @override
  Widget build(BuildContext context) {
    final value = (_dragging ?? widget.value.toDouble()).clamp(widget.min.toDouble(), 100.0);
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 4, 16, 4),
      child: Row(
        children: [
          Icon(widget.icon, semanticLabel: widget.label),
          Expanded(
            child: Slider(
              value: value,
              min: widget.min.toDouble(),
              max: 100,
              divisions: (100 - widget.min) ~/ 5,
              semanticFormatterCallback: (v) => '${widget.label} ${v.round()}%',
              onChanged: (v) => setState(() => _dragging = v),
              onChangeEnd: (v) {
                widget.onChanged(v.round());
                setState(() => _dragging = null);
              },
            ),
          ),
          SizedBox(width: 44, child: Text('${value.round()}%', textAlign: TextAlign.end)),
        ],
      ),
    );
  }
}

class _Menu extends StatelessWidget {
  const _Menu(this.gadget);
  final Gadget gadget;

  Future<void> _run(BuildContext context, String title, String detail, Future<void> Function() action) async {
    final sure = await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: Text('$title?'),
        content: Text(detail),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context, false), child: const Text('Cancel')),
          FilledButton(onPressed: () => Navigator.pop(context, true), child: Text(title)),
        ],
      ),
    );
    if ((sure ?? false) && context.mounted) await attempt(context, action);
  }

  @override
  Widget build(BuildContext context) {
    final here = gadget.phase == Phase.ready;
    return MenuAnchor(
      builder: (context, menu, _) => IconButton(
        tooltip: 'More',
        icon: const Icon(Icons.more_vert),
        onPressed: () => menu.isOpen ? menu.close() : menu.open(),
      ),
      menuChildren: [
        MenuItemButton(
          onPressed: here
              ? () => _run(context, 'Restart', 'It is back in about ten seconds.', gadget.restart)
              : null,
          child: const Text('Restart'),
        ),
        MenuItemButton(
          onPressed: here
              ? () => _run(context, 'Power off', 'Press the gadget’s top button to turn it on again.', gadget.powerOff)
              : null,
          child: const Text('Power off'),
        ),
        MenuItemButton(
          onPressed: () => _run(
            context,
            'Remove from this phone',
            gadget.state?.locked ?? false
                ? 'It stays locked, and this phone can no longer unlock it. Unlock it first.'
                : 'The gadget keeps its Wi-Fi and stays connected to Nod.',
            gadget.forget,
          ),
          child: const Text('Remove from this phone'),
        ),
      ],
    );
  }
}

class DetailsPage extends StatelessWidget {
  const DetailsPage(this.gadget, {super.key});
  final Gadget gadget;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: gadget,
    builder: (context, _) {
      final state = gadget.state;
      if (state == null) return const NodScreen(title: 'Details', children: [Text('The gadget is out of reach.')]);
      final up = state.uptime;
      final rows = {
        'Name': gadget.name,
        'Battery': [
          if (state.battery != null) '${state.battery}%',
          '${(state.millivolts / 1000).toStringAsFixed(2)} V',
          if (state.charging) 'charging',
        ].join(', '),
        'Internet': switch (state.via) {
          'wifi' => 'Wi-Fi',
          'phone' => 'This phone',
          _ => 'None',
        },
        if (state.wifi.isNotEmpty) 'Wi-Fi': '${state.wifi}, ${state.signal} dBm',
        if (state.ip.isNotEmpty) 'IP address': state.ip,
        'Nod server': state.server.isEmpty ? 'Not set' : state.server,
        'Nod': !state.paired
            ? 'Not paired'
            : state.online
            ? 'Connected'
            : 'Offline',
        'Firmware': state.firmware,
        'On for': up.inHours > 0 ? '${up.inHours} h ${up.inMinutes % 60} min' : '${up.inMinutes} min',
        'Free memory': _size(state.freeMemory),
      };
      return NodScreen(
        title: 'Details',
        children: [
          Card(
            child: Column(
              children: [
                for (final MapEntry(:key, :value) in rows.entries)
                  ListTile(title: Text(key), subtitle: SelectableText(value)),
              ],
            ),
          ),
        ],
      );
    },
  );
}

class FirmwarePage extends StatefulWidget {
  const FirmwarePage(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<FirmwarePage> createState() => _FirmwarePageState();
}

class _FirmwarePageState extends State<FirmwarePage> {
  late Future<Release?> _release = widget.gadget.newestRelease();
  double? _progress;
  String? _result;

  // Checked before anything is sent; the gadget checks it once more.
  Future<void> _fromFile() async {
    final file = await openFile();
    if (file == null) return;
    try {
      if (await file.length() > maxFirmware) throw GadgetError('This is not a firmware file. Choose nod_gadget.bin.');
      final image = await file.readAsBytes();
      final version = checkFirmware(image);
      if (!mounted) return;
      final installed = widget.gadget.state?.firmware ?? '';
      final sure = await showDialog<bool>(
        context: context,
        builder: (context) => AlertDialog(
          title: Text('Install version $version?'),
          content: Text(
            'The file is complete and made for this gadget. '
            '${isNewer(installed, version) ? 'It is older than version $installed, which is installed now.' : 'Installed now: version $installed.'}',
          ),
          actions: [
            TextButton(onPressed: () => Navigator.pop(context, false), child: const Text('Cancel')),
            FilledButton(onPressed: () => Navigator.pop(context, true), child: const Text('Install')),
          ],
        ),
      );
      if (sure ?? false) await _install(version, () async => image);
    } on Exception catch (e) {
      if (mounted) setState(() => _result = '$e');
    }
  }

  Future<void> _install(String version, Future<Uint8List> Function() image) async {
    setState(() {
      _progress = 0;
      _result = null;
    });
    try {
      await widget.gadget.withScreenOn(
        () async => widget.gadget.install(await image(), (p) {
          if (mounted && ((p - (_progress ?? 0)).abs() > 0.004 || p == 1)) setState(() => _progress = p);
        }),
      );
      _result = 'Installed. The gadget is restarting with version $version.';
    } on Exception catch (e) {
      _result = '$e The gadget keeps its current version.';
    }
    if (mounted) setState(() => _progress = null);
  }

  Future<void> _installRelease(Release release) =>
      _install(release.version, () => widget.gadget.downloadFirmware(release));

  @override
  Widget build(BuildContext context) {
    final text = Theme.of(context).textTheme;
    final installed = widget.gadget.state?.firmware ?? '';
    return PopScope(
      canPop: _progress == null,
      child: NodScreen(
        title: 'Firmware',
        children: [
          const SizedBox(height: 12),
          Center(
            child: GadgetFace(
              level: _progress ?? 1,
              title: _progress == null ? installed : '${(_progress! * 100).round()}%',
              subtitle: _progress == null ? 'installed' : 'updating',
            ),
          ),
          const SizedBox(height: 28),
          if (_progress != null)
            Text(
              'Keep the phone near the gadget. If anything goes wrong, it keeps its current version.',
              style: text.bodyLarge,
              textAlign: TextAlign.center,
            )
          else if (_result != null)
            Text(_result!, style: text.bodyLarge, textAlign: TextAlign.center)
          else
            FutureBuilder(
              future: _release,
              builder: (context, snapshot) {
                if (snapshot.connectionState != ConnectionState.done) return const LinearProgressIndicator();
                final release = snapshot.data;
                if (snapshot.hasError || release == null) {
                  return Column(
                    children: [
                      Text(
                        snapshot.hasError ? '${snapshot.error}' : 'No firmware has been published yet.',
                        style: text.bodyLarge,
                        textAlign: TextAlign.center,
                      ),
                      const SizedBox(height: 16),
                      OutlinedButton(
                        onPressed: () => setState(() {
                          _release = widget.gadget.newestRelease();
                        }),
                        child: const Text('Try again'),
                      ),
                    ],
                  );
                }
                final newer = isNewer(release.version, installed);
                return Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    Text(
                      newer ? 'Version ${release.version} is ready' : 'You have the newest version',
                      style: text.headlineSmall,
                      textAlign: TextAlign.center,
                    ),
                    const SizedBox(height: 20),
                    newer
                        ? FilledButton(onPressed: () => _installRelease(release), child: const Text('Install'))
                        : OutlinedButton(onPressed: () => _installRelease(release), child: const Text('Install it again')),
                  ],
                );
              },
            ),
          if (_progress == null) ...[
            const SizedBox(height: 24),
            TextButton.icon(
              onPressed: _fromFile,
              icon: const Icon(Icons.folder_open_outlined),
              label: const Text('Choose a file on this phone'),
            ),
          ],
        ],
      ),
    );
  }
}

/// What the app does with the location, before Android asks for it.
class LocationNotice extends StatelessWidget {
  const LocationNotice({super.key});

  @override
  Widget build(BuildContext context) => AlertDialog(
    scrollable: true,
    title: const Text('Use your location?'),
    content: const Text(
      'Nod Gadget Helper collects location data to save where this phone was when it lost your gadget, '
      'even when the app is closed or not in use.\n\n'
      'It looks only at that moment and keeps only the last place. The place stays on this phone. '
      'The app does not send it to anyone and does not use it for ads.\n\n'
      'Android asks you next. Choose “Allow all the time”, because the phone is usually in a pocket when a gadget gets lost.',
    ),
    actions: [
      TextButton(onPressed: () => Navigator.pop(context, false), child: const Text('No thanks')),
      FilledButton(onPressed: () => Navigator.pop(context, true), child: const Text('Continue')),
    ],
  );
}
