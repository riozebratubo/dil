// dil::alarm on iOS 26 and later (D92 stage 4, the user's pick): AlarmKit, a real alarm
// that rings through silent mode and Focus, on the lock screen, with a Stop button and the
// alarm's first action as the secondary one. Swift only, so this file is the bridge: a few
// C functions (@_cdecl) dil_alarm_ios.mm calls, and two it is called back on
// (dil_alarm_ios_fired, dil_alarm_ios_acted). Compiled for an app with ALARMS, AlarmKit
// weak-linked: before iOS 26 dil_alarmkit_available() is false and the notification
// fallback rings instead.

import Foundation
#if canImport(AlarmKit)
import AlarmKit
import AppIntents
import SwiftUI
#endif

@_silgen_name("dil_alarm_ios_fired")
func dilAlarmFired(_ id: Int32)

@_silgen_name("dil_alarm_ios_acted")
func dilAlarmActed(_ id: Int32, _ action: UnsafePointer<CChar>)

/// Our ids as AlarmKit's UUIDs, and back: the id in the last twelve hex digits.
func dilUUID(_ id: Int32) -> UUID {
    UUID(uuidString: String(format: "D1A1A12E-0000-4000-8000-%012X", UInt32(bitPattern: id))) ?? UUID()
}

func dilId(_ u: UUID) -> Int32? {
    let s = u.uuidString
    guard s.hasPrefix("D1A1A12E-0000-4000-8000-"), let v = UInt32(s.suffix(12), radix: 16) else { return nil }
    return Int32(bitPattern: v)
}

#if canImport(AlarmKit)
@available(iOS 26.0, *)
struct DilAlarmMetadata: AlarmMetadata {}

/// The secondary button: opens the app and hands the action to dil::alarm.
@available(iOS 26.0, *)
struct DilAlarmAction: LiveActivityIntent {
    static var title: LocalizedStringResource = "Alarm action"
    static var openAppWhenRun: Bool = true
    @Parameter(title: "Alarm") var alarm: Int
    @Parameter(title: "Action") var action: String

    init() {}
    init(alarm: Int32, action: String) {
        self.alarm = Int(alarm)
        self.action = action
    }

    func perform() async throws -> some IntentResult {
        action.withCString { dilAlarmActed(Int32(alarm), $0) }
        return .result()
    }
}

@available(iOS 26.0, *)
final class DilAlarmWatch {
    static var started = false
    /// While the app runs: an alarm of ours that starts alerting is told.
    static func start() {
        if started { return }
        started = true
        Task {
            for await alarms in AlarmManager.shared.alarmUpdates {
                for a in alarms where a.state == .alerting {
                    if let id = dilId(a.id) { dilAlarmFired(id) }
                }
            }
        }
    }
}
#endif

/// Whether AlarmKit is here (iOS 26) and allowed. Not asked yet: asked now, in the
/// background (the person answers a prompt on the main thread, which must not wait for
/// it), and false this time -- the alarm being set rings as a notification.
@_cdecl("dil_alarmkit_available")
public func dilAlarmKitAvailable() -> Bool {
    #if canImport(AlarmKit)
    if #available(iOS 26.0, *) {
        let m = AlarmManager.shared
        switch m.authorizationState {
        case .authorized:
            DilAlarmWatch.start()
            return true
        case .notDetermined:
            Task { _ = try? await m.requestAuthorization() }
            return false
        default:
            return false
        }
    }
    #endif
    return false
}

/// Schedules alarm `id` at `at` (seconds since 1970): `title`, and the secondary button
/// (`actionId` / `actionLabel`, both nil for none). Handed to AlarmKit without waiting: a
/// refusal is logged.
@_cdecl("dil_alarmkit_schedule")
public func dilAlarmKitSchedule(_ id: Int32, _ at: Double, _ title: UnsafePointer<CChar>,
                                _ actionId: UnsafePointer<CChar>?, _ actionLabel: UnsafePointer<CChar>?) -> Bool {
    #if canImport(AlarmKit)
    if #available(iOS 26.0, *) {
        let stop = AlarmButton(text: "Stop", textColor: .white, systemImageName: "stop.circle")
        var second: AlarmButton? = nil
        var intent: DilAlarmAction? = nil
        if let aid = actionId, let label = actionLabel {
            second = AlarmButton(text: LocalizedStringResource(stringLiteral: String(cString: label)), textColor: .white,
                                 systemImageName: "arrow.forward.circle")
            intent = DilAlarmAction(alarm: id, action: String(cString: aid))
        }
        let alert = AlarmPresentation.Alert(title: LocalizedStringResource(stringLiteral: String(cString: title)),
                                            stopButton: stop, secondaryButton: second,
                                            secondaryButtonBehavior: second == nil ? nil : .custom)
        let attrs = AlarmAttributes<DilAlarmMetadata>(presentation: AlarmPresentation(alert: alert), tintColor: .orange)
        let config = AlarmManager.AlarmConfiguration<DilAlarmMetadata>(
            schedule: .fixed(Date(timeIntervalSince1970: at)), attributes: attrs, secondaryIntent: intent)
        Task {
            do {
                _ = try await AlarmManager.shared.schedule(id: dilUUID(id), configuration: config)
            } catch {
                NSLog("dil.alarm: AlarmKit refused alarm %d: %@", id, String(describing: error))
            }
        }
        return true
    }
    #endif
    return false
}

/// Takes alarm `id` away (harmless when there is none).
@_cdecl("dil_alarmkit_cancel")
public func dilAlarmKitCancel(_ id: Int32) {
    #if canImport(AlarmKit)
    if #available(iOS 26.0, *) {
        try? AlarmManager.shared.cancel(id: dilUUID(id))
    }
    #endif
}
