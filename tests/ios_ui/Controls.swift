import XCTest
final class Controls: XCTestCase {
    func testRacePauseResume() throws {
        continueAfterFailure = false
        let app = XCUIApplication(bundleIdentifier: "com.misterrnobe.flatout2.ios")
        app.launchArguments = ["--ios-mode=race", "--ios-run-id=ui-race-\(UUID().uuidString)",
                               "-FO2AutoHideTouchControls", "NO", "-AppleLanguages", "(ru)"]
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launch()
        XCTAssertTrue(app.buttons["Нитро"].waitForExistence(timeout: 150))
        XCTAssertTrue(app.buttons["Газ"].exists)
        XCTAssertTrue(app.buttons["Тормоз"].exists)
        app.buttons["Газ"].press(forDuration: 2)
        app.buttons["Влево"].press(forDuration: 0.5)
        attach(app, "race-controls")
        app.buttons["Пауза"].tap()
        XCTAssertTrue(app.buttons["Назад"].waitForExistence(timeout: 10))
        XCTAssertTrue(app.buttons["ОК"].exists)
        XCTAssertFalse(app.buttons["Газ"].exists)
        attach(app, "pause-controls")
        app.buttons["Назад"].tap()
        XCTAssertTrue(app.buttons["Газ"].waitForExistence(timeout: 10))
        XCUIDevice.shared.press(.home)
        sleep(3)
        XCUIDevice.shared.orientation = .landscapeLeft
        app.activate()
        XCTAssertTrue(app.buttons["Газ"].waitForExistence(timeout: 15))
        attach(app, "resumed-controls")
    }
    func testInteractiveControls() throws {
        continueAfterFailure = false
        executionTimeAllowance = 900
        let app = XCUIApplication(bundleIdentifier: "com.misterrnobe.flatout2.ios")
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--ios-mode=race", "--ios-run-id=ui-stunt-\(UUID().uuidString)",
                               "-FO2AutoHideTouchControls", "NO", "-AppleLanguages", "(ru)"]
        app.launch()
        XCTAssertTrue(app.buttons["Нитро"].waitForExistence(timeout: 150))
        let folder = URL(fileURLWithPath: #filePath).deletingLastPathComponent().appendingPathComponent("commands")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let deadline = Date().addingTimeInterval(800)
        while Date() < deadline {
            let files = try FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil).filter { $0.lastPathComponent.hasPrefix("command-") }.sorted { $0.path < $1.path }
            guard let file = files.first else { Thread.sleep(forTimeInterval: 0.25); continue }
            let data = try Data(contentsOf: file)
            let command = try JSONSerialization.jsonObject(with: data) as! [String: Any]
            let id = command["id"] as! String
            try FileManager.default.removeItem(at: file)
            if command["action"] as? String == "stop" { return }
            if let label = command["button"] as? String {
                let b = app.buttons[label]
                XCTAssertTrue(b.waitForExistence(timeout: 5), "Missing button: " + label)
                if let duration = command["duration"] as? Double { b.press(forDuration: duration) } else { b.tap() }
            }
            if command["action"] as? String == "home" { XCUIDevice.shared.press(.home) }
            if command["action"] as? String == "activate" { app.activate() }
            Thread.sleep(forTimeInterval: command["wait"] as? Double ?? 1)
            let screenshot = app.screenshot()
            try screenshot.pngRepresentation.write(to: folder.appendingPathComponent(id + ".png"))
            let response: [String: Any] = ["id": id, "buttons": app.buttons.allElementsBoundByIndex.map { $0.label }, "state": app.state.rawValue]
            try JSONSerialization.data(withJSONObject: response, options: .prettyPrinted).write(to: folder.appendingPathComponent(id + ".json"))
        }
        XCTFail("Interactive UI test timed out")
    }
    func testLauncherGraphics() {
        continueAfterFailure = false
        let app = XCUIApplication(bundleIdentifier: "com.misterrnobe.flatout2.ios")
        app.launchArguments = ["-FO2AutoHideTouchControls", "NO", "-AppleLanguages", "(ru)"]
        app.launchEnvironment["SDL_AUDIODRIVER"] = "dummy"
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launch()
        let sizes = app.segmentedControls["launcher-resolution"].buttons
        let limits = app.segmentedControls["launcher-fps"].buttons
        let play = app.buttons["launcher-play"]
        let ssr = app.switches["launcher-ssr"]
        XCTAssertTrue(sizes["1280×720"].waitForExistence(timeout: 10))
        XCTAssertEqual(play.label, "Играть")
        XCTAssertEqual(ssr.label, "Отражения (SSR)")
        XCTAssertFalse(app.buttons["Runtime"].exists)
        XCTAssertFalse(app.buttons["Metal resources"].exists)
        XCTAssertFalse(app.buttons["Metal GPU"].exists)
        let resolution = sizes["1280×720"].isSelected ? sizes["1920×1080"] : sizes["1280×720"]
        let fps = limits["60"].isSelected ? limits["30"] : limits["60"]
        resolution.tap()
        fps.tap()
        let priorSSR = ssr.value as? String
        ssr.tap()
        let selectedSSR = ssr.value as? String
        XCTAssertNotEqual(selectedSSR, priorSSR)
        XCTAssertTrue(resolution.isSelected)
        XCTAssertTrue(fps.isSelected)
        let shot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        shot.name = "graphics-launcher"
        shot.lifetime = .keepAlways
        add(shot)
        play.tap()
        XCTAssertTrue(app.buttons["ОК"].waitForExistence(timeout: 20))
        app.terminate()
        app.launch()
        XCTAssertTrue(resolution.waitForExistence(timeout: 10))
        XCTAssertTrue(resolution.isSelected)
        XCTAssertTrue(fps.isSelected)
        XCTAssertEqual(ssr.value as? String, selectedSSR)
        app.terminate()
        app.launchArguments = ["-AppleLanguages", "(fr)"]
        app.launch()
        XCTAssertTrue(play.waitForExistence(timeout: 10))
        XCTAssertEqual(play.label, "Jouer")
        XCTAssertEqual(ssr.label, "Reflets (SSR)")
        app.terminate()
    }
    func attach(_ app: XCUIApplication, _ name: String) {
        let a = XCTAttachment(screenshot: app.screenshot())
        a.name = name; a.lifetime = .keepAlways; add(a)
    }
}
