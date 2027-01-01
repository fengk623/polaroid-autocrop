# FrameKeeper desktop app (RFC-0011): Qt Quick, Basic style + own theme, one QML module.
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2)
qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(FrameKeeper WIN32 MACOSX_BUNDLE src/main.cpp)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(FrameKeeper
  URI FrameKeeper
  VERSION 1.0
  QML_FILES
    qml/Main.qml qml/Theme.qml qml/Icon.qml qml/FkButton.qml qml/ToolBtn.qml qml/Segmented.qml
    qml/Section.qml qml/FieldRow.qml qml/NumField.qml qml/FkCombo.qml qml/FkCheck.qml qml/Badge.qml qml/NoPrintsBadge.qml
    qml/TopBar.qml qml/LeftRail.qml qml/RightRail.qml qml/Filmstrip.qml qml/CanvasArea.qml qml/RailGrip.qml qml/EdgeStrip.qml qml/WorkflowSteps.qml
    qml/FkDialog.qml qml/ExportDialog.qml qml/RelinkDialog.qml qml/FinalDialog.qml qml/SettingsDialog.qml
    qml/AboutDialog.qml qml/ProblemReportDialog.qml qml/NameDialog.qml qml/LibraryDialog.qml qml/WorkspaceSwitch.qml qml/LibraryRail.qml qml/HomePage.qml qml/LibraryView.qml qml/LibraryCell.qml qml/LibraryInfo.qml qml/SourceControls.qml qml/Toasts.qml qml/AppMenuBar.qml qml/MacMenuBar.qml qml/FkSpin.qml qml/FkSlider.qml
    qml/FkMenu.qml qml/FkMenuItem.qml qml/ActivityIndicator.qml
    qml/RatingStars.qml qml/ColorLabelPicker.qml qml/FlagButtons.qml qml/Hud.qml
    qml/FkButtonRow.qml qml/FkDetails.qml
    qml/EmptyState.qml qml/LibrarySingleView.qml
  SOURCES
    src/AppController.hpp src/AppController.cpp src/Models.hpp src/Models.cpp src/Jobs.hpp src/Jobs.cpp
    src/Display.hpp src/Display.cpp src/ScanCanvas.hpp src/ScanCanvas.cpp src/ImageProvider.hpp
    src/ImageProvider.cpp src/Translator.hpp src/Translator.cpp src/SelfTest.hpp src/SelfTest.cpp src/SelfTestLifecycle.cpp src/SelfTestRatings.cpp src/SelfTestWorkspace.cpp src/SelfTestPanels.cpp src/SelfTestPerf.cpp src/SelfTestDialogs.cpp src/SelfTestLibrary.cpp src/SelfTestLibraryCell.cpp src/SelfTestEditFlows.cpp src/SelfTestFilmstrip.cpp src/SelfTestLibraryFlows.cpp src/SelfTestLarge.cpp src/SelfTestReview.cpp src/SelfTestFileUrls.cpp src/SelfTestScanFormats.cpp src/SelfTestLows.cpp src/SelfTestMenuKeys.cpp src/SelfTestWinAcceptance.cpp src/SelfTestWinAcceptanceUi.cpp src/SelfTestWinRound2.cpp src/SelfTestWinRound3.cpp src/SelfTestWinRound4.cpp
    src/util.hpp src/util.cpp src/Diagnostics.hpp src/Diagnostics.cpp src/ShiftTap.hpp src/ShiftTap.cpp src/MemoryPressure.hpp src/MemoryPressure.cpp
  RESOURCES
    resources/icon.png
    i18n/zh_CN.json
    i18n/zh_TW.json
    i18n/ja.json
)

target_include_directories(FrameKeeper PRIVATE src)
# core headers use names such as `slots`: keep Qt's lowercase keywords off (Q_SIGNALS / Q_EMIT)
target_compile_definitions(FrameKeeper PRIVATE QT_NO_KEYWORDS)
target_link_libraries(FrameKeeper PRIVATE fk::core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)

set_target_properties(FrameKeeper PROPERTIES
  OUTPUT_NAME "${FK_EXECUTABLE_NAME}"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
  MACOSX_BUNDLE_GUI_IDENTIFIER "${FK_BUNDLE_ID}"
  MACOSX_BUNDLE_BUNDLE_NAME "${FK_PRODUCT_NAME}"
  MACOSX_BUNDLE_BUNDLE_VERSION "${FK_VERSION_NUMERIC}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${FK_VERSION_NUMERIC}"
  MACOSX_BUNDLE_ICON_FILE "FrameKeeper.icns"
)
# A-L-L13: the App Nap activity while a library is held (Objective-C++ on Apple, a no-op elsewhere)
if(APPLE)
  target_sources(FrameKeeper PRIVATE src/AppNap.hpp src/AppNap.mm)
  set_source_files_properties(src/AppNap.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(FrameKeeper PRIVATE "-framework Foundation")
else()
  target_sources(FrameKeeper PRIVATE src/AppNap.hpp src/AppNap.cpp)
endif()
if(APPLE)
  set(_icns "${CMAKE_CURRENT_SOURCE_DIR}/resources/FrameKeeper.icns")
  target_sources(FrameKeeper PRIVATE "${_icns}")
  set_source_files_properties("${_icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
elseif(WIN32)
  configure_file(packaging/windows/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
  target_sources(FrameKeeper PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
  if(MSVC) # long paths (A-L-M4); the linker merges it into its manifest
    target_sources(FrameKeeper PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/FrameKeeper.manifest")
  endif()
endif()

install(TARGETS FrameKeeper BUNDLE DESTINATION . RUNTIME DESTINATION .)
