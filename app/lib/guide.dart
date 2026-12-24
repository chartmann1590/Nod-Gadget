import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'about.dart';
import 'ads.dart';
import 'face.dart';

/// One step of a chapter. [code] is something to type on a computer.
typedef GuideStep = ({String title, String text, String? code});

typedef Chapter = ({String title, String about, String picture, String alt, String page, List<GuideStep> steps});

extension ChapterLink on Chapter {
  String get link => '${website}tutorials/$page/';
}

GuideStep _step(String title, String text, [String? code]) => (title: title, text: text, code: code);

/// The same steps as the tutorials on the website, short enough for a phone.
final List<Chapter> chapters = [
  (
    title: 'What you need',
    about: 'The display, a Nod server, and a cable',
    picture: 'need',
    alt: 'A round gadget, a USB cable, Wi-Fi at 2.4 gigahertz, and a computer that runs Nod',
    page: 'what-you-need',
    steps: [
      _step(
        'The display',
        'A Waveshare ESP32-S3-Touch-AMOLED-1.75C, with the C at the end. The 1.75 without the C is wired differently and '
            'does not work. To carry it around, get the version with a battery.',
      ),
      _step('A USB data cable', 'Many cables only charge. If a computer does not see the gadget, try another cable first.'),
      _step(
        'Your own Nod server',
        'Nod is an open-source assistant that you run yourself. It has to run from its source code with Docker. The '
            'desktop app cannot be extended for the gadget.',
      ),
      _step(
        'A voice provider in Nod',
        'It turns your speech into text, and the answers into speech. Set it up in Nod’s settings before you start.',
      ),
      _step('2.4 GHz Wi-Fi', 'The gadget cannot see 5 GHz networks. Without Wi-Fi it can use this phone’s internet.'),
    ],
  ),
  (
    title: 'Give Nod an address',
    about: 'So that the gadget reaches it from anywhere',
    picture: 'address',
    alt: 'The gadget reaches the Nod server through an encrypted address that only opens the gadget’s part',
    page: 'address',
    steps: [
      _step(
        'Do you have one already?',
        'If you open Nod at an address that starts with https://, also away from home, use that one and go to the next '
            'chapter.',
      ),
      _step(
        'The easiest way: Tailscale Funnel',
        'Free, and you need no domain. Install Tailscale on the computer that runs Nod, sign in, and run this there. On '
            'Linux, put sudo in front.',
        'tailscale funnel --bg --https=8443 --set-path=/api/gadget http://127.0.0.1:4310/api/gadget',
      ),
      _step(
        'Write down the address',
        'It prints something like https://my-server.tail1234.ts.net:8443/api/gadget. Your address is the part before /api. '
            'A new address can take ten minutes to work.',
      ),
      _step(
        'You own a domain?',
        'Then Cloudflare Tunnel gives you a nicer address, such as https://gadget.example.com. The tutorial shows how.',
      ),
      _step(
        'Is that safe?',
        'Only the gadget’s part of Nod can be reached this way. Your chats, settings and Nod’s website cannot. Each gadget '
            'has its own key, which you can cancel in Nod.',
      ),
    ],
  ),
  (
    title: 'Add the gadget to Nod',
    about: 'Two lines on the computer that runs Nod',
    picture: 'addon',
    alt: 'A terminal in which the add-on script ends with: Done. Nod answers gadgets at your address',
    page: 'add-on',
    steps: [
      _step(
        'Open a terminal',
        'On the computer that runs Nod. On Windows, use a WSL or Git Bash window. Get the add-on first:',
        'git clone https://github.com/chartmann1590/Nod-Gadget.git',
      ),
      _step(
        'Run the script',
        'Replace ~/nod with the folder of your Nod source, and the address with yours.',
        'sh Nod-Gadget/nod-server/add-gadget.sh ~/nod https://nod.example.com',
      ),
      _step(
        'Wait a few minutes',
        'It adds a Devices page and restarts Nod. Your chats, memory and keys stay as they are. If the add-on does not fit '
            'your version of Nod, it says so and changes nothing.',
      ),
      _step('Look for “Done”', 'It ends with: Nod answers gadgets at your address.'),
    ],
  ),
  (
    title: 'Install the firmware',
    about: 'From a browser on a computer',
    picture: 'firmware',
    alt: 'A browser with an Install button, and the gadget connected to it with a USB cable',
    page: 'firmware',
    steps: [
      _step(
        'Open the installer',
        'On a computer, in Chrome or Edge. Phones cannot do this step.',
        'https://chartmann1590.github.io/Nod-Gadget/install/',
      ),
      _step('Connect the gadget', 'Plug it in with the USB data cable.'),
      _step('Press Install', 'Choose “USB JTAG/serial” in the list, and wait until it says that it is complete.'),
      _step(
        'It is not in the list?',
        'Try another cable. If that does not help, hold the gadget’s bottom button while you plug it in.',
      ),
    ],
  ),
  (
    title: 'Connect it with this app',
    about: 'A PIN, your address and a six-digit code',
    picture: 'connect',
    alt: 'The gadget shows a PIN, and the phone asks for it',
    page: 'connect',
    steps: [
      _step(
        'Turn the gadget on',
        'Press its top button. A new gadget is ready for the phone right away. On one you have used before, open Settings, '
            'then Phone app.',
      ),
      _step('Press “Find my gadget”', 'On the first page of this app. Choose your gadget when it appears.'),
      _step('Type the PIN', 'The gadget shows six digits. Your phone asks for them once.'),
      _step(
        'Get a code from Nod',
        'In Nod, open Devices and choose Add device. It shows your address and a six-digit code, which works once and for a '
            'few minutes.',
      ),
      _step(
        'Enter both here',
        'The app says “Paired” when it worked. Then add your Wi-Fi in the app, so that the gadget also works without this '
            'phone.',
      ),
      _step(
        'Let it run in the background',
        'When the app offers this, press Allow. Without it, Android may cut the gadget off when your screen is dark.',
      ),
    ],
  ),
  (
    title: 'Use your gadget',
    about: 'Two buttons and a touch screen',
    picture: 'use',
    alt: 'The gadget. Top button: press for the screen, hold to talk. Bottom button: press for a dark screen, hold to power off',
    page: 'use',
    steps: [
      _step('Talk', 'Hold the top button, say what you need, and let go. It records only while you hold it.'),
      _step('Read or listen', 'Your words and the answer appear on the screen, and the answer is read out loud.'),
      _step('Say yes or no', 'When Nod needs permission, the gadget shows what it wants to do. Approve or deny it there.'),
      _step('Look at your tasks', 'Tasks shows what Nod is working on, what is scheduled, and what it needs to ask you.'),
      _step('Turn it off', 'Press the bottom button for a dark screen. Hold it to power off, even when something hangs.'),
      _step(
        'Away from home',
        'While this phone is near, the gadget uses its internet over Bluetooth. You do not need a hotspot.',
      ),
    ],
  ),
  (
    title: 'When something does not work',
    about: 'The usual causes, and what helps',
    picture: 'help',
    alt: 'The gadget with a question mark on its screen',
    page: 'help',
    steps: [
      _step(
        'The app does not find the gadget',
        'On the gadget, open Settings, then Phone app. Another phone that is connected keeps it hidden.',
      ),
      _step(
        'It could not pair',
        'Remove “Nod Gadget” from the Bluetooth list in your phone’s settings, and try again.',
      ),
      _step(
        'Network not found',
        'It must be 2.4 GHz. In a phone’s hotspot settings, look for “2.4 GHz”, “band” or “extend compatibility”.',
      ),
      _step(
        'Nothing answered at that address',
        'Open your address with /api/gadget/poll behind it in a browser, with Wi-Fi off. “Device token required” is the '
            'right answer.',
      ),
      _step('Wrong or expired code', 'Make a new one in Nod under Devices, Add device.'),
      _step('It answers but does not speak', 'Check the volume, and the voice provider in Nod’s settings.'),
      _step(
        'It does not react at all',
        'Hold the bottom button for two seconds to power off. Then press the top button.',
      ),
    ],
  ),
];

class GuidePage extends StatelessWidget {
  const GuidePage({super.key});

  @override
  Widget build(BuildContext context) {
    final muted = Theme.of(
      context,
    ).textTheme.bodyLarge?.copyWith(color: Theme.of(context).colorScheme.onSurfaceVariant);
    return NodScreen(
      title: 'Guide',
      children: [
        Text('From a bare display to talking to your own Nod. The first four steps need a computer.', style: muted),
        const SizedBox(height: 20),
        Card(
          child: Column(
            children: [
              for (final (i, chapter) in chapters.indexed)
                ListTile(
                  contentPadding: const EdgeInsets.symmetric(horizontal: 20, vertical: 4),
                  leading: i < 5
                      ? Text(
                          '${i + 1}',
                          style: Theme.of(
                            context,
                          ).textTheme.headlineSmall?.copyWith(color: Theme.of(context).colorScheme.primary),
                        )
                      : Icon(
                          i == 5 ? Icons.mic_none : Icons.help_outline,
                          color: Theme.of(context).colorScheme.primary,
                        ),
                  title: Text(chapter.title),
                  subtitle: Text(chapter.about),
                  trailing: const Icon(Icons.chevron_right),
                  onTap: () => Navigator.push(
                    context,
                    MaterialPageRoute<void>(builder: (_) => ChapterPage(chapter)),
                  ),
                ),
            ],
          ),
        ),
        const SizedBox(height: 8),
        OutlinedButton.icon(
          onPressed: () => attempt(context, () => openPage('${website}tutorials/')),
          icon: const Icon(Icons.open_in_new),
          label: const Text('All tutorials on the website'),
        ),
      ],
    );
  }
}

class ChapterPage extends StatelessWidget {
  const ChapterPage(this.chapter, {super.key});
  final Chapter chapter;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final muted = theme.textTheme.bodyLarge?.copyWith(color: theme.colorScheme.onSurfaceVariant);
    final next = chapters.indexOf(chapter) + 1;
    return NodScreen(
      title: chapter.title,
      bottom: const AdBar(),
      children: [
        ClipRRect(
          borderRadius: BorderRadius.circular(24),
          child: AspectRatio(
            aspectRatio: 16 / 9,
            child: Image.asset('assets/guide/${chapter.picture}.webp', semanticLabel: chapter.alt, fit: BoxFit.cover),
          ),
        ),
        const SizedBox(height: 24),
        for (final step in chapter.steps) ...[
          Text(step.title, style: theme.textTheme.titleMedium),
          const SizedBox(height: 4),
          Text(step.text, style: muted),
          if (step.code case final code?) _Code(code),
          const SizedBox(height: 20),
        ],
        FilledButton.icon(
          onPressed: () => attempt(context, () => openPage(chapter.link)),
          icon: const Icon(Icons.open_in_new),
          label: const Text('Open the full tutorial'),
        ),
        if (next < chapters.length) ...[
          const SizedBox(height: 12),
          OutlinedButton(
            onPressed: () => Navigator.pushReplacement(
              context,
              MaterialPageRoute<void>(builder: (_) => ChapterPage(chapters[next])),
            ),
            child: Text('Next: ${chapters[next].title}', textAlign: TextAlign.center),
          ),
        ],
      ],
    );
  }
}

/// Something to type on a computer. Copy it, and send it there.
class _Code extends StatelessWidget {
  const _Code(this.code);
  final String code;

  @override
  Widget build(BuildContext context) => Card(
    margin: const EdgeInsets.only(top: 12),
    color: Theme.of(context).colorScheme.surfaceContainerHigh,
    child: Padding(
      padding: const EdgeInsets.fromLTRB(16, 4, 4, 4),
      child: Row(
        children: [
          Expanded(
            child: Padding(
              padding: const EdgeInsets.symmetric(vertical: 10),
              child: SelectableText(code, style: const TextStyle(fontFamily: 'monospace', fontSize: 14, height: 1.5)),
            ),
          ),
          IconButton(
            tooltip: 'Copy',
            icon: const Icon(Icons.copy),
            onPressed: () => attempt(
              context,
              () => Clipboard.setData(ClipboardData(text: code)),
              done: 'Copied',
            ),
          ),
        ],
      ),
    ),
  );
}
