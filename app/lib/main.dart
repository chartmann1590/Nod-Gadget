import 'package:material_ui/material_ui.dart';

import 'gadget.dart';
import 'home.dart';
import 'setup.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  final gadget = Gadget();
  runApp(NodGadgetApp(gadget));
  gadget.start();
}

ThemeData nodTheme(Brightness brightness) {
  final dark = brightness == Brightness.dark;
  final colors = ColorScheme.fromSeed(seedColor: const Color(0xFFF472B6), brightness: brightness).copyWith(
    primary: dark ? const Color(0xFFF472B6) : const Color(0xFFB4256F),
    onPrimary: dark ? const Color(0xFF2A0617) : Colors.white,
    surface: dark ? const Color(0xFF0B0B10) : const Color(0xFFFBF8F6),
    onSurface: dark ? const Color(0xFFF4F2EA) : const Color(0xFF1C1A22),
    onSurfaceVariant: dark ? const Color(0xFFB0ADBD) : const Color(0xFF5F5B6B),
    surfaceContainer: dark ? const Color(0xFF181820) : Colors.white,
    surfaceContainerHigh: dark ? const Color(0xFF24242F) : const Color(0xFFF1ECEA),
    outlineVariant: dark ? const Color(0xFF2C2B38) : const Color(0xFFE6DFDC),
  );
  const shape = RoundedRectangleBorder(borderRadius: BorderRadius.all(Radius.circular(16)));
  return ThemeData(
    colorScheme: colors,
    scaffoldBackgroundColor: colors.surface,
    appBarTheme: AppBarTheme(backgroundColor: colors.surface, scrolledUnderElevation: 0, centerTitle: false),
    cardTheme: CardThemeData(
      color: colors.surfaceContainer,
      elevation: 0,
      margin: const EdgeInsets.only(bottom: 12),
      clipBehavior: Clip.antiAlias,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(24),
        side: BorderSide(color: colors.outlineVariant),
      ),
    ),
    filledButtonTheme: FilledButtonThemeData(style: FilledButton.styleFrom(minimumSize: const Size(64, 52), shape: shape)),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(minimumSize: const Size(64, 52), shape: shape),
    ),
    inputDecorationTheme: InputDecorationTheme(
      filled: true,
      fillColor: colors.surfaceContainerHigh,
      border: const OutlineInputBorder(
        borderRadius: BorderRadius.all(Radius.circular(16)),
        borderSide: BorderSide.none,
      ),
    ),
    snackBarTheme: const SnackBarThemeData(behavior: SnackBarBehavior.floating),
  );
}

class NodGadgetApp extends StatefulWidget {
  const NodGadgetApp(this.gadget, {super.key});
  final Gadget gadget;
  @override
  State<NodGadgetApp> createState() => _NodGadgetAppState();
}

class _NodGadgetAppState extends State<NodGadgetApp> {
  late final AppLifecycleListener _lifecycle = AppLifecycleListener(
    onStateChange: (state) => widget.gadget.setVisible(state == AppLifecycleState.resumed),
  );

  @override
  void initState() {
    super.initState();
    _lifecycle;
  }

  @override
  void dispose() {
    _lifecycle.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => MaterialApp(
    title: 'Nod Gadget Helper',
    debugShowCheckedModeBanner: false,
    theme: nodTheme(Brightness.light),
    darkTheme: nodTheme(Brightness.dark),
    home: ListenableBuilder(
      listenable: widget.gadget,
      builder: (context, _) {
        final gadget = widget.gadget;
        return switch (gadget.phase) {
          Phase.loading => const Scaffold(),
          Phase.noGadget || Phase.connecting => FindPage(gadget),
          Phase.ready when gadget.state!.needsSetup => NodPage(gadget, first: true),
          _ => HomePage(gadget),
        };
      },
    ),
  );
}
