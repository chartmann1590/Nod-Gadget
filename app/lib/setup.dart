import 'dart:async';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:universal_ble/universal_ble.dart';

import 'about.dart';
import 'face.dart';
import 'gadget.dart';
import 'guide.dart';

/// Looks for gadgets nearby and pairs with one.
class FindPage extends StatefulWidget {
  const FindPage(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<FindPage> createState() => _FindPageState();
}

class _FindPageState extends State<FindPage> {
  final _found = <String, BleDevice>{};
  StreamSubscription<BleDevice>? _scan;
  String? _problem;

  Future<void> _search() async {
    setState(() {
      _problem = null;
      _found.clear();
    });
    try {
      final results = await widget.gadget.scan();
      await _scan?.cancel();
      _scan = results.listen((device) {
        if (mounted) setState(() => _found[device.deviceId] = device);
      });
      if (mounted) setState(() {});
    } on Exception catch (e) {
      if (mounted) setState(() => _problem = '$e'.contains('Turn on') ? '$e' : 'Allow Bluetooth access, then try again.');
    }
  }

  Future<void> _choose(BleDevice device) async {
    setState(() => _problem = null);
    try {
      await widget.gadget.adopt(device);
    } on Exception catch (e) {
      if (mounted) setState(() => _problem = '$e');
    }
  }

  @override
  void dispose() {
    _scan?.cancel();
    widget.gadget.stopScan();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final text = Theme.of(context).textTheme;
    final muted = Theme.of(context).colorScheme.onSurfaceVariant;
    final connecting = widget.gadget.phase == Phase.connecting;
    final searching = _scan != null;
    return NodScreen(
      children: [
        const SizedBox(height: 24),
        Center(
          child: GadgetFace(
            title: connecting ? 'PIN' : 'Hello',
            subtitle: connecting ? 'shows on the gadget' : 'I am your Nod Gadget',
          ),
        ),
        const SizedBox(height: 32),
        Text(connecting ? 'Type the PIN' : 'Connect your gadget', style: text.headlineMedium),
        const SizedBox(height: 8),
        Text(
          connecting
              ? 'Your phone asks for the six digits on the gadget’s screen. If it does not, look in the phone’s notifications.'
              : 'Turn the gadget on and keep it close. If you have used it before, open Settings on it, then Phone app.',
          style: text.bodyLarge?.copyWith(color: muted),
        ),
        const SizedBox(height: 24),
        if (_problem != null) ...[
          Text(_problem!, style: text.bodyLarge?.copyWith(color: Theme.of(context).colorScheme.error)),
          const SizedBox(height: 16),
        ],
        if (connecting)
          const LinearProgressIndicator()
        else ...[
          for (final device in _found.values)
            Card(
              child: ListTile(
                contentPadding: const EdgeInsets.symmetric(horizontal: 20, vertical: 8),
                title: Text(device.name ?? 'Nod Gadget'),
                subtitle: Text((device.rssi ?? -100) > -65 ? 'Right here' : 'Nearby'),
                trailing: const Icon(Icons.arrow_forward),
                onTap: () => _choose(device),
              ),
            ),
          if (searching && _found.isEmpty) ...[
            const LinearProgressIndicator(),
            const SizedBox(height: 12),
            Text('Searching…', style: text.bodyLarge),
          ],
          if (!searching || _problem != null)
            FilledButton(onPressed: _search, child: Text(_problem == null ? 'Find my gadget' : 'Try again')),
          const SizedBox(height: 12),
          OutlinedButton(
            onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => const GuidePage())),
            child: const Text('Set up a new gadget'),
          ),
          const SizedBox(height: 12),
          TextButton(onPressed: widget.gadget.startDemo, child: const Text('Look around without a gadget')),
          TextButton(
            onPressed: () => Navigator.push(
              context,
              MaterialPageRoute<void>(builder: (_) => AboutPage(widget.gadget)),
            ),
            child: const Text('About this app'),
          ),
        ],
      ],
    );
  }
}

/// The Nod server: its address and the pairing code.
class NodPage extends StatefulWidget {
  const NodPage(this.gadget, {super.key, this.first = false});
  final Gadget gadget;
  final bool first; // part of setting up, not opened from the home page
  @override
  State<NodPage> createState() => _NodPageState();
}

class _NodPageState extends State<NodPage> {
  late final _address = TextEditingController(text: widget.gadget.state?.server);
  final _code = TextEditingController();
  bool _busy = false;
  String? _message;
  bool _good = false;

  @override
  void dispose() {
    _address.dispose();
    _code.dispose();
    super.dispose();
  }

  Future<void> _connect() async {
    final gadget = widget.gadget;
    final address = _address.text.trim(), code = _code.text.trim();
    if (address.isEmpty) return setState(() => _message = 'Enter the address of your Nod server.');
    if (code.length != 6) return setState(() => _message = 'Enter the six digits from Nod.');
    setState(() {
      _busy = true;
      _message = null;
    });
    try {
      await gadget.setServer(address);
      var message = await gadget.result();
      _good = message.startsWith('Found');
      if (_good) {
        await gadget.pairWithNod(code);
        message = await gadget.result();
        _good = message.startsWith('Paired');
      }
      _message = message;
      if (_good) {
        await gadget.refresh();
        if (mounted && !widget.first) Navigator.pop(context);
      }
    } on Exception catch (e) {
      _good = false;
      _message = '$e';
    }
    if (mounted) setState(() => _busy = false);
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final muted = theme.textTheme.bodyLarge?.copyWith(color: theme.colorScheme.onSurfaceVariant);
    return NodScreen(
      title: widget.first ? 'Connect to Nod' : 'Nod server',
      actions: [
        if (widget.first)
          TextButton(
            onPressed: () => Navigator.push(
              context,
              MaterialPageRoute<void>(builder: (_) => WifiPage(widget.gadget)),
            ),
            child: const Text('Wi-Fi'),
          ),
      ],
      children: [
        Text('In Nod, open Devices and choose Add device. It shows the address and a six-digit code.', style: muted),
        const SizedBox(height: 12),
        Align(
          alignment: Alignment.centerLeft,
          child: TextButton(
            onPressed: () => Navigator.push(context, MaterialPageRoute<void>(builder: (_) => const GuidePage())),
            child: const Text('No Devices page in Nod? See the guide'),
          ),
        ),
        const SizedBox(height: 12),
        if (widget.gadget.demo) ...[
          Text('This is an example. Any address and any six digits work.', style: theme.textTheme.bodyLarge),
          const SizedBox(height: 12),
        ],
        TextField(
          controller: _address,
          enabled: !_busy,
          keyboardType: TextInputType.url,
          autocorrect: false,
          textInputAction: TextInputAction.next,
          decoration: const InputDecoration(labelText: 'Address', hintText: 'https://nod.example.com'),
        ),
        const SizedBox(height: 12),
        TextField(
          controller: _code,
          enabled: !_busy,
          keyboardType: TextInputType.number,
          inputFormatters: [FilteringTextInputFormatter.digitsOnly, LengthLimitingTextInputFormatter(6)],
          onSubmitted: (_) => _connect(),
          decoration: const InputDecoration(labelText: 'Code', hintText: '123456'),
        ),
        const SizedBox(height: 20),
        FilledButton(onPressed: _busy ? null : _connect, child: Text(_busy ? 'Connecting…' : 'Connect')),
        const SizedBox(height: 16),
        if (_busy) const LinearProgressIndicator(),
        if (_message != null)
          Semantics(
            liveRegion: true,
            child: Text(
              _message!,
              style: theme.textTheme.bodyLarge?.copyWith(color: _good ? null : theme.colorScheme.error),
            ),
          ),
        const SizedBox(height: 24),
        Text(
          'Use an address that also works away from home, so the gadget can come along. '
          'Until it knows a Wi-Fi network, it uses this phone’s internet.',
          style: muted,
        ),
        if (!widget.first && (widget.gadget.state?.paired ?? false)) ...[
          const SizedBox(height: 32),
          OutlinedButton(
            onPressed: () async {
              if (await attempt(context, widget.gadget.unpairFromNod) && context.mounted) Navigator.pop(context);
            },
            child: const Text('Disconnect from Nod'),
          ),
        ],
      ],
    );
  }
}

class WifiPage extends StatefulWidget {
  const WifiPage(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<WifiPage> createState() => _WifiPageState();
}

class _WifiPageState extends State<WifiPage> {
  @override
  void initState() {
    super.initState();
    widget.gadget.searchNetworks().catchError((Object _) {});
  }

  Future<void> _join([String? network]) async {
    final result = await showDialog<(String, String)>(context: context, builder: (_) => _JoinDialog(network));
    if (result == null || !mounted) return;
    await attempt(context, () => widget.gadget.addNetwork(result.$1, result.$2));
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: widget.gadget,
    builder: (context, _) {
      final state = widget.gadget.state;
      final text = Theme.of(context).textTheme;
      final muted = Theme.of(context).colorScheme.onSurfaceVariant;
      if (state == null) return const NodScreen(title: 'Wi-Fi', children: [Text('The gadget is out of reach.')]);
      final others = state.networksInRange.where((n) => !state.savedNetworks.contains(n)).toList();
      return NodScreen(
        title: 'Wi-Fi',
        actions: [
          IconButton(
            tooltip: 'Search again',
            onPressed: state.scanning ? null : () => attempt(context, widget.gadget.searchNetworks),
            icon: const Icon(Icons.refresh),
          ),
        ],
        children: [
          Text(
            'The gadget joins whichever of its networks is in range. It only sees 2.4 GHz Wi-Fi.',
            style: text.bodyLarge?.copyWith(color: muted),
          ),
          const SizedBox(height: 16),
          if (state.joining.isNotEmpty) ...[
            Text('Joining ${state.joining}…', style: text.bodyLarge),
            const SizedBox(height: 8),
            const LinearProgressIndicator(),
            const SizedBox(height: 16),
          ] else if (state.wifiError.isNotEmpty) ...[
            Text(state.wifiError, style: text.bodyLarge?.copyWith(color: Theme.of(context).colorScheme.error)),
            const SizedBox(height: 16),
          ],
          if (state.savedNetworks.isNotEmpty) ...[
            Text('Saved', style: text.titleMedium),
            const SizedBox(height: 8),
            Card(
              child: Column(
                children: [
                  for (final network in state.savedNetworks)
                    ListTile(
                      title: Text(network),
                      subtitle: network == state.wifi ? Text('Connected, ${state.signal} dBm') : null,
                      trailing: IconButton(
                        tooltip: 'Forget $network',
                        icon: const Icon(Icons.delete_outline),
                        onPressed: () => attempt(context, () => widget.gadget.forgetNetwork(network)),
                      ),
                    ),
                ],
              ),
            ),
            const SizedBox(height: 12),
          ],
          Text(state.scanning ? 'Searching…' : 'In range', style: text.titleMedium),
          const SizedBox(height: 8),
          Card(
            child: Column(
              children: [
                for (final network in others) ListTile(title: Text(network), onTap: () => _join(network)),
                ListTile(leading: const Icon(Icons.add), title: const Text('Another network'), onTap: _join),
              ],
            ),
          ),
        ],
      );
    },
  );
}

class _JoinDialog extends StatefulWidget {
  const _JoinDialog(this.network);
  final String? network;
  @override
  State<_JoinDialog> createState() => _JoinDialogState();
}

class _JoinDialogState extends State<_JoinDialog> {
  late final _name = TextEditingController(text: widget.network);
  final _password = TextEditingController();
  bool _hidden = true;

  @override
  void dispose() {
    _name.dispose();
    _password.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => AlertDialog(
    title: Text(widget.network ?? 'Another network'),
    content: Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        if (widget.network == null) ...[
          TextField(controller: _name, maxLength: 32, autocorrect: false, decoration: const InputDecoration(labelText: 'Name')),
          const SizedBox(height: 12),
        ],
        TextField(
          controller: _password,
          autofocus: widget.network != null,
          obscureText: _hidden,
          autocorrect: false,
          decoration: InputDecoration(
            labelText: 'Password',
            suffixIcon: IconButton(
              tooltip: _hidden ? 'Show password' : 'Hide password',
              icon: Icon(_hidden ? Icons.visibility : Icons.visibility_off),
              onPressed: () => setState(() => _hidden = !_hidden),
            ),
          ),
        ),
      ],
    ),
    actions: [
      TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
      FilledButton(
        onPressed: () {
          if (_name.text.isNotEmpty) Navigator.pop(context, (_name.text, _password.text));
        },
        child: const Text('Join'),
      ),
    ],
  );
}
