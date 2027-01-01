import 'dart:io';

import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import 'face.dart';
import 'gadget.dart';
import 'link.dart' show GadgetError;

const _project = 'https://github.com/chartmann1590/Nod-Gadget';

/// This app: its version, its updates, and where to read more.
class AboutPage extends StatelessWidget {
  const AboutPage(this.gadget, {super.key});
  final Gadget gadget;

  Future<void> _open(String address) async {
    if (!await launchUrl(Uri.parse(address), mode: LaunchMode.externalApplication)) {
      throw GadgetError('No browser was found on this phone.');
    }
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: gadget,
    builder: (context, _) {
      final text = Theme.of(context).textTheme;
      final muted = text.bodyLarge?.copyWith(color: Theme.of(context).colorScheme.onSurfaceVariant);
      final checked = gadget.appChecked;
      final newer = gadget.newerApp;
      final state = gadget.state;
      return NodScreen(
        title: 'About',
        children: [
          const SizedBox(height: 12),
          const Center(child: GadgetFace(level: 1, title: appVersion, subtitle: 'app version')),
          const SizedBox(height: 24),
          Semantics(
            liveRegion: true,
            child: Text(
              gadget.checkingApp
                  ? 'Checking…'
                  : newer != null
                  ? 'Version $newer is ready'
                  : checked != null
                  ? 'You have the newest version'
                  : 'Nod Gadget',
              style: text.headlineSmall,
              textAlign: TextAlign.center,
            ),
          ),
          const SizedBox(height: 4),
          Text(
            checked == null
                ? 'Updates come from your Nod server.'
                : 'Checked at ${TimeOfDay.fromDateTime(checked).format(context)}',
            style: muted,
            textAlign: TextAlign.center,
          ),
          const SizedBox(height: 24),
          if (newer != null) ...[AppUpdateCard(gadget), const SizedBox(height: 8)],
          _checkButton(context, newer != null),
          const SizedBox(height: 24),
          if (state != null)
            Card(
              child: Column(
                children: [
                  ListTile(title: const Text('Gadget firmware'), subtitle: Text('Version ${state.firmware}')),
                  if (state.server.isNotEmpty)
                    ListTile(
                      title: const Text('Nod server'),
                      subtitle: Text(Uri.tryParse(state.server)?.host ?? state.server),
                    ),
                ],
              ),
            ),
          Card(
            child: Column(
              children: [
                ListTile(
                  title: const Text('Guide'),
                  subtitle: const Text('Setting up, buttons, and what to do when something does not work'),
                  trailing: const Icon(Icons.open_in_new),
                  onTap: () => attempt(context, () => _open('$_project/blob/main/docs/SETUP.md')),
                ),
                ListTile(
                  title: const Text('Source code'),
                  subtitle: const Text('The app, the firmware and the Nod add-on'),
                  trailing: const Icon(Icons.open_in_new),
                  onTap: () => attempt(context, () => _open(_project)),
                ),
                ListTile(
                  title: const Text('Licenses'),
                  subtitle: const Text('Of the open-source software in this app'),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () =>
                      showLicensePage(context: context, applicationName: 'Nod Gadget', applicationVersion: appVersion),
                ),
              ],
            ),
          ),
          const SizedBox(height: 12),
          Text(
            'This app sends what you say only to your own Nod server. No account, no tracking.',
            style: muted,
            textAlign: TextAlign.center,
          ),
        ],
      );
    },
  );

  // The main button, unless there is an update to install.
  Widget _checkButton(BuildContext context, bool quiet) {
    final onPressed = gadget.checkingApp ? null : () => attempt(context, gadget.lookForApp);
    const icon = Icon(Icons.refresh);
    const label = Text('Check for updates');
    return SizedBox(
      width: double.infinity,
      child: quiet
          ? OutlinedButton.icon(onPressed: onPressed, icon: icon, label: label)
          : FilledButton.icon(onPressed: onPressed, icon: icon, label: label),
    );
  }
}

/// The Nod server has a newer version of this app.
class AppUpdateCard extends StatefulWidget {
  const AppUpdateCard(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<AppUpdateCard> createState() => _AppUpdateCardState();
}

class _AppUpdateCardState extends State<AppUpdateCard> {
  double? _progress;

  Future<void> _update() async {
    setState(() => _progress = 0);
    await attempt(
      context,
      () => widget.gadget.withScreenOn(
        () => widget.gadget.updateApp((p) {
          if (mounted && (p - _progress!).abs() > 0.01) setState(() => _progress = p);
        }),
      ),
    );
    if (mounted) setState(() => _progress = null);
  }

  @override
  Widget build(BuildContext context) => Card(
    color: Theme.of(context).colorScheme.surfaceContainerHigh,
    child: Column(
      children: [
        ListTile(
          leading: const Icon(Icons.system_update_outlined),
          title: Text('App version ${widget.gadget.newerApp} is ready'),
          subtitle: Text(
            _progress != null
                ? 'Downloading…'
                : Platform.isAndroid
                ? 'From your Nod server'
                : 'Get it under Devices in Nod, and install it the way you installed this one',
          ),
          trailing: Platform.isAndroid && _progress == null
              ? FilledButton(onPressed: _update, child: const Text('Update'))
              : null,
        ),
        if (_progress != null) LinearProgressIndicator(value: _progress),
      ],
    ),
  );
}
