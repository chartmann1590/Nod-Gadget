import 'dart:async';
import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:google_mobile_ads/google_mobile_ads.dart';
import 'package:material_ui/material_ui.dart';

/// The banner from AdMob. Without one, Google's public test banner is shown.
const _unit = String.fromEnvironment('ADMOB_BANNER_ID', defaultValue: 'ca-app-pub-3940256099942544/9214589741');

/// Asks for consent where the law wants it, and only then starts the ads.
class Ads {
  static Future<bool>? _ready;

  /// Whether ads may be requested. The first call asks, if it has to.
  static Future<bool> ready() => _ready ??= _start();

  static Future<bool> _start() async {
    final asked = Completer<void>();
    void done([Object? _]) {
      if (!asked.isCompleted) asked.complete();
    }

    ConsentInformation.instance.requestConsentInfoUpdate(
      ConsentRequestParameters(),
      () => ConsentForm.loadAndShowConsentFormIfRequired(done),
      done, // offline, for example: the choice from last time counts
    );
    await asked.future;
    if (!await ConsentInformation.instance.canRequestAds()) {
      _ready = null; // ask again next time
      return false;
    }
    await MobileAds.instance.initialize();
    // Nothing about weapons, gambling and the like next to a tool for the home.
    await MobileAds.instance.updateRequestConfiguration(RequestConfiguration(maxAdContentRating: MaxAdContentRating.pg));
    return true;
  }

  /// Whether this person must be able to change their choice.
  static Future<bool> hasChoices() async =>
      _supported &&
      await ConsentInformation.instance.getPrivacyOptionsRequirementStatus() == PrivacyOptionsRequirementStatus.required;

  static Future<void> showChoices() {
    final closed = Completer<void>();
    ConsentForm.showPrivacyOptionsForm((error) {
      _ready = null;
      error == null ? closed.complete() : closed.completeError(Exception('The choices could not be opened. Try again.'));
    });
    return closed.future;
  }

  static bool get _supported => !kIsWeb && Platform.isAndroid;
}

/// One banner under the page, apart from the buttons. It exists only while the
/// app is on the screen: the app itself keeps running for the gadget.
class AdBar extends StatefulWidget {
  const AdBar({super.key});
  @override
  State<AdBar> createState() => _AdBarState();
}

class _AdBarState extends State<AdBar> {
  late final AppLifecycleListener _lifecycle;
  BannerAd? _ad;
  AdSize? _size; // its place is kept free while it loads, so that no button moves
  int _width = 0, _attempt = 0;

  @override
  void initState() {
    super.initState();
    _lifecycle = AppLifecycleListener(onShow: _load, onHide: _drop);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    final width = MediaQuery.sizeOf(context).width.truncate();
    if (width == _width) return;
    _width = width;
    _drop();
    _load();
  }

  Future<void> _load() async {
    if (!Ads._supported) return;
    final attempt = ++_attempt;
    final size = await AdSize.getLargeAnchoredAdaptiveBannerAdSize(_width);
    if (size == null || attempt != _attempt) return;
    setState(() => _size = size);
    final allowed = await Ads.ready();
    if (attempt != _attempt) return;
    if (!allowed) return setState(() => _size = null);
    await BannerAd(
      adUnitId: _unit,
      size: size,
      request: const AdRequest(),
      listener: BannerAdListener(
        onAdLoaded: (ad) {
          if (attempt != _attempt) return ad.dispose().ignore();
          setState(() => _ad = ad as BannerAd);
        },
        onAdFailedToLoad: (ad, _) {
          ad.dispose();
          if (attempt == _attempt) setState(() => _size = null);
        },
      ),
    ).load();
  }

  // At once, not after the next frame: in the background there is none.
  void _drop() {
    _attempt++;
    final old = _ad;
    if (old == null) return;
    setState(() => _ad = null);
    old.dispose();
  }

  @override
  void dispose() {
    _attempt++;
    _lifecycle.dispose();
    _ad?.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final ad = _ad, size = _size;
    if (size == null) return const SizedBox.shrink();
    return SafeArea(
      top: false,
      child: Container(
        padding: const EdgeInsets.only(top: 12),
        decoration: BoxDecoration(
          border: Border(top: BorderSide(color: Theme.of(context).colorScheme.outlineVariant)),
        ),
        alignment: Alignment.center,
        height: size.height + 13,
        child: SizedBox(
          width: size.width.toDouble(),
          height: size.height.toDouble(),
          child: ad == null ? null : AdWidget(ad: ad),
        ),
      ),
    );
  }
}
