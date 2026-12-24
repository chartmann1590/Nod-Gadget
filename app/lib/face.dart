import 'dart:math';

import 'package:material_ui/material_ui.dart';

/// The gadget's round screen. The ring is its battery, or the progress of an update.
class GadgetFace extends StatelessWidget {
  const GadgetFace({
    super.key,
    this.level,
    this.title = '',
    this.subtitle = '',
    this.active = true,
    this.alert = false,
    this.size = 232,
  });
  final double? level;
  final String title, subtitle;
  final bool active, alert;
  final double size;

  @override
  Widget build(BuildContext context) {
    final still = MediaQuery.disableAnimationsOf(context);
    return Semantics(
      label: '$title. $subtitle',
      excludeSemantics: true,
      child: TweenAnimationBuilder(
        tween: Tween(end: level ?? 0),
        duration: still ? Duration.zero : const Duration(milliseconds: 700),
        curve: Curves.easeOutCubic,
        builder: (context, value, child) => CustomPaint(
          painter: _FacePainter(value, active, alert, (level ?? 1) < 0.2),
          child: child,
        ),
        child: SizedBox.square(
          dimension: size,
          child: Padding(
            padding: EdgeInsets.all(size * 0.16),
            child: FittedBox(
              fit: BoxFit.scaleDown,
              child: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  _Eyes(open: active),
                  const SizedBox(height: 16),
                  Text(
                    title,
                    style: const TextStyle(
                      color: Color(0xFFF4F2EA),
                      fontSize: 34,
                      fontWeight: FontWeight.w600,
                      height: 1.1,
                      fontFeatures: [FontFeature.tabularFigures()],
                    ),
                  ),
                  const SizedBox(height: 4),
                  Text(subtitle, style: const TextStyle(color: Color(0xFFB0ADBD), fontSize: 15)),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class _Eyes extends StatelessWidget {
  const _Eyes({required this.open});
  final bool open;
  @override
  Widget build(BuildContext context) => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      for (var i = 0; i < 2; i++)
        AnimatedContainer(
          duration: const Duration(milliseconds: 300),
          margin: const EdgeInsets.symmetric(horizontal: 9),
          width: 14,
          height: open ? 22 : 4,
          decoration: BoxDecoration(
            color: open ? const Color(0xFFF4F2EA) : const Color(0xFF6B6879),
            borderRadius: BorderRadius.circular(8),
          ),
        ),
    ],
  );
}

class _FacePainter extends CustomPainter {
  _FacePainter(this.level, this.active, this.alert, this.low);
  final double level;
  final bool active, alert, low;

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    final radius = size.shortestSide / 2;
    canvas
      ..drawCircle(center, radius, Paint()..color = const Color(0xFF3A3947))
      ..drawCircle(center, radius - 3, Paint()..color = alert ? const Color(0xFF6B1743) : const Color(0xFF050507));
    final ring = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 9
      ..strokeCap = StrokeCap.round
      ..color = const Color(0xFF23222E);
    final box = Rect.fromCircle(center: center, radius: radius - 17);
    canvas.drawArc(box, 0, 2 * pi, false, ring);
    if (level > 0) {
      ring.color = !active
          ? const Color(0xFF6B6879)
          : low
          ? const Color(0xFFFF8B8F)
          : const Color(0xFFF472B6);
      canvas.drawArc(box, -pi / 2, 2 * pi * level.clamp(0, 1), false, ring);
    }
  }

  @override
  bool shouldRepaint(_FacePainter old) =>
      old.level != level || old.active != active || old.alert != alert || old.low != low;
}

/// Runs [action] and shows what went wrong, if anything did.
Future<bool> attempt(BuildContext context, Future<void> Function() action, {String? done}) async {
  final messenger = ScaffoldMessenger.of(context);
  void say(String text) => messenger
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text(text)));
  try {
    await action();
    if (done != null) say(done);
    return true;
  } on Exception catch (e) {
    say('$e'.replaceFirst('Exception: ', ''));
    return false;
  }
}

/// Centres pages on tablets.
class NodScreen extends StatelessWidget {
  const NodScreen({super.key, this.title, required this.children, this.actions, this.bottom});
  final String? title;
  final List<Widget> children;
  final List<Widget>? actions;
  final Widget? bottom;
  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: title == null ? null : AppBar(title: Text(title!), actions: actions),
    bottomNavigationBar: bottom,
    body: SafeArea(
      child: Center(
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 560),
          child: ListView(padding: const EdgeInsets.fromLTRB(20, 12, 20, 32), children: children),
        ),
      ),
    ),
  );
}
