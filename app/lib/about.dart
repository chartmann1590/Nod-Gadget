import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import 'ads.dart';
import 'face.dart';
import 'gadget.dart';
import 'link.dart' show GadgetError;

const website = 'https://chartmann1590.github.io/Nod-Gadget/';

Future<void> openPage(String address) async {
  if (!await launchUrl(Uri.parse(address), mode: LaunchMode.externalApplication)) {
    throw GadgetError('No browser was found on this phone.');
  }
}

/// This app: its version, privacy, and where to get help.
class AboutPage extends StatefulWidget {
  const AboutPage(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<AboutPage> createState() => _AboutPageState();
}

class _AboutPageState extends State<AboutPage> {
  late final Future<bool> _choices = Ads.hasChoices();

  @override
  Widget build(BuildContext context) {
    final text = Theme.of(context).textTheme;
    final muted = text.bodyLarge?.copyWith(color: Theme.of(context).colorScheme.onSurfaceVariant);
    final state = widget.gadget.state;
    ListTile page(String title, String about, String address) => ListTile(
      title: Text(title),
      subtitle: Text(about),
      trailing: const Icon(Icons.open_in_new),
      onTap: () => attempt(context, () => openPage(address)),
    );
    return NodScreen(
      title: 'About',
      children: [
        const SizedBox(height: 12),
        const Center(child: GadgetFace(level: 1, title: appVersion, subtitle: 'app version')),
        const SizedBox(height: 24),
        Text('Nod Gadget Helper', style: text.headlineSmall, textAlign: TextAlign.center),
        const SizedBox(height: 4),
        Text('Updates come from Google Play.', style: muted, textAlign: TextAlign.center),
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
              page('Privacy policy', 'What this app and its ads do with your data', '${website}privacy-play/'),
              FutureBuilder(
                future: _choices,
                builder: (context, choices) => choices.data != true
                    ? const SizedBox.shrink()
                    : ListTile(
                        title: const Text('Ad privacy choices'),
                        subtitle: const Text('Change what you allowed'),
                        trailing: const Icon(Icons.chevron_right),
                        onTap: () => attempt(context, Ads.showChoices),
                      ),
              ),
              page('Tutorials', 'With pictures, on the website', '${website}tutorials/'),
              page('Get help', 'Report a problem or ask a question', 'https://github.com/chartmann1590/Nod-Gadget/issues'),
              ListTile(
                title: const Text('Licenses'),
                subtitle: const Text('Of the open-source software in this app'),
                trailing: const Icon(Icons.chevron_right),
                onTap: () => showLicensePage(
                  context: context,
                  applicationName: 'Nod Gadget Helper',
                  applicationVersion: appVersion,
                ),
              ),
            ],
          ),
        ),
        const SizedBox(height: 12),
        Text(
          'What you say goes only to your own Nod server. The ads never get it.\n\n'
          'An independent app. Not made by or affiliated with n8n, who make Nod, or Waveshare, who make the display.',
          style: muted,
          textAlign: TextAlign.center,
        ),
      ],
    );
  }
}
