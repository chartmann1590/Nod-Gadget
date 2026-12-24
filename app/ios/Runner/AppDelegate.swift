import CoreLocation
import Flutter
import UIKit
import UserNotifications

@main
@objc class AppDelegate: FlutterAppDelegate, FlutterImplicitEngineDelegate {
  private let location = CLLocationManager()

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }

  func didInitializeImplicitFlutterEngine(_ engineBridge: FlutterImplicitEngineBridge) {
    GeneratedPluginRegistrant.register(with: engineBridge.pluginRegistry)
    FlutterMethodChannel(
      name: "nod_gadget/phone", binaryMessenger: engineBridge.applicationRegistrar.messenger()
    ).setMethodCallHandler { [weak self] call, result in
      switch call.method {
      case "always":  // the location plugin only asks for "While Using the App"
        self?.location.requestAlwaysAuthorization()
      case "update":
        self?.announce(version: call.arguments as? String ?? "")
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
