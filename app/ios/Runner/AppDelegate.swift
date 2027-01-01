import CoreLocation
import Flutter
import UIKit
import UserNotifications

@main
@objc class AppDelegate: FlutterAppDelegate, FlutterImplicitEngineDelegate {
  private let location = CLLocationManager()
  private let compass = Compass()

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }

  func didInitializeImplicitFlutterEngine(_ engineBridge: FlutterImplicitEngineBridge) {
    GeneratedPluginRegistrant.register(with: engineBridge.pluginRegistry)
    FlutterEventChannel(
      name: "nod_gadget/heading", binaryMessenger: engineBridge.applicationRegistrar.messenger()
    ).setStreamHandler(compass)
    FlutterMethodChannel(
      name: "nod_gadget/phone", binaryMessenger: engineBridge.applicationRegistrar.messenger()
    ).setMethodCallHandler { [weak self] call, result in
      switch call.method {
      case "always":  // the location plugin only asks for "While Using the App"
        self?.location.requestAlwaysAuthorization()
      case "update":
        self?.announce(version: call.arguments as? String ?? "")
      case "screenOn":  // during an update
        UIApplication.shared.isIdleTimerDisabled = call.arguments as? Bool ?? false
      default:
        return result(FlutterMethodNotImplemented)
      }
      result(nil)
    }
  }

  /// Tells the owner about a new version. iOS does not let the app install it itself.
  private func announce(version: String) {
    let center = UNUserNotificationCenter.current()
    center.requestAuthorization(options: [.alert, .sound]) { allowed, _ in
      guard allowed else { return }
      let content = UNMutableNotificationContent()
      content.title = "App update ready"
      content.body = "Version \(version) is on your Nod server, under Devices."
      content.sound = .default
      center.add(UNNotificationRequest(identifier: "update", content: content, trigger: nil))
    }
  }
}

/// Which way the phone points, in degrees from north.
class Compass: NSObject, FlutterStreamHandler, CLLocationManagerDelegate {
  private let manager = CLLocationManager()
  private var sink: FlutterEventSink?

  func onListen(withArguments arguments: Any?, eventSink events: @escaping FlutterEventSink) -> FlutterError? {
    guard CLLocationManager.headingAvailable() else {
      return FlutterError(code: "compass", message: "This phone has no compass", details: nil)
    }
    sink = events
    manager.delegate = self
    manager.startUpdatingHeading()
    return nil
  }

  func onCancel(withArguments arguments: Any?) -> FlutterError? {
    manager.stopUpdatingHeading()
    sink = nil
    return nil
  }

  func locationManager(_ manager: CLLocationManager, didUpdateHeading new: CLHeading) {
    guard new.headingAccuracy >= 0 else { return }
    // The map's north, once iOS knows where the phone is.
    sink?(new.trueHeading >= 0 ? new.trueHeading : new.magneticHeading)
  }
}
