if(DEFINED ENV{QT_DIR})
    list(APPEND CMAKE_PREFIX_PATH "$ENV{QT_DIR}")
endif()
find_package(Qt6 6.5 QUIET COMPONENTS Widgets Network OPTIONAL_COMPONENTS LinguistTools)
if(NOT Qt6_FOUND)
    message(WARNING "Qt6 not found: skipping the desktop app. Set QT_DIR / CMAKE_PREFIX_PATH or use -DTOB_BUILD_APP=OFF.")
    return()
endif()

qt_standard_project_setup()
# The app compiles alongside the engine, not after it: moc reads only the app's own headers, so it need not wait for
# the engine to be built (CMake's default), and the libraries below are plain add_library (qt_add_library would add
# QML type extraction, which waits for the engine too).
set(CMAKE_AUTOGEN_ORIGIN_DEPENDS OFF)

# The tabs, editors and dialogs that TorchOfBuilding and tob_craft_selftest share, in one library: each is compiled
# once per configuration, however many of the two get built.
add_library(tob_app_ui STATIC
    Editors.h
    Editors.cpp
    GearView.h
    GearView.cpp
    PricelessLook.h
    PricelessLook.cpp
    GearPicker.h
    GearPicker.cpp
    NewItemWizard.h
    NewItemWizard.cpp
    CraftDialog.h
    CraftDialog.cpp
    CraftUndo.h
    CraftUndo.cpp
    CraftBase.cpp
    CraftBlend.cpp
    DpsStrip.h
    DpsStrip.cpp
    CheckColour.h
    CaptureCopies.h
    CaptureCopies.cpp
    Preferences.h
    Preferences.cpp
    BuildFiles.h
    BuildFiles.cpp
    ModDps.h
    ModDps.cpp
    CraftModDps.cpp
    HeroModDps.cpp
    SlateModDps.cpp
    DpsAsk.h
    DpsAsk.cpp
    LoadoutBar.h
    LoadoutBar.cpp
    NotesPage.h
    NotesPage.cpp
    CraftBoard.h
    CraftBoard.cpp
    HeroEditor.h
    HeroEditor.cpp
    HeroBoard.h
    HeroBoard.cpp
    TalentEditor.h
    TalentEditor.cpp
    PrismDialog.h
    PrismDialog.cpp
    PrismBoard.cpp PrismCard.cpp
    SlateEditor.h
    SlateEditor.cpp
    Effects.h
    HoverStyle.h
    HoverStyle.cpp
    MenuStyle.h
    MenuStyle.cpp
    ValueSlider.h
    ValueSlider.cpp
    KeywordNames.h
    KeywordNames.cpp
    Keywords.h
    Keywords.cpp
    Lang.h
    Lang.cpp
    Theme.h
    Theme.cpp
    StatRows.h
    Wording.h
    Wording.cpp
    StatRows.cpp
    GameFolder.h
    GameFolder.cpp
    GameLog.h
    GameLog.cpp
    PriceCheck.h
    PriceCheck.cpp
    MapLog.h
    MapLog.cpp
    GameLogWatcher.h
    GameLogWatcher.cpp
    GameItemsDialog.h
    GameItemsDialog.cpp
    PactEditor.h
    PactEditor.cpp
    PactGives.cpp
    FollowerEditor.h
    FollowerEditor.cpp
    Searchable.h
    Searchable.cpp
    SkillBoard.h
    SkillBoard.cpp
    SkillCard.h
    SkillCard.cpp
    DpsRank.h
    DpsRank.cpp
    SkillPicker.h
    SkillPicker.cpp
    GameImages.h
    GameImages.cpp
    PassThread.h
    PassThread.cpp
    CraftCost.h
    CraftCost.cpp
    UpgradeOptions.h
    UpgradeOptions.cpp
    UpgradeMoreOptions.cpp
    UpgradeMoreCards.h
    UpgradeMoreCards.cpp
    UpgradeTalents.h
    UpgradeTalents.cpp
    UpgradeCard.h
    UpgradeCard.cpp
    UpgradeRules.h
    UpgradeRules.cpp
    NetherrealmPanel.h
    NetherrealmPanel.cpp
    NetherrealmPage.h
    NetherrealmPage.cpp
    MobTable.h
    MobTable.cpp
    VoidChartWindow.h
    VoidChartWindow.cpp
    UpgradesPage.h
    UpgradesPage.cpp
    EngineWords.h
    EngineWordTables.h
    EngineWords.cpp
    EngineWordsSheet.cpp
    EngineWordsCalcs.cpp
    EngineWordsUpgrades.cpp
    EngineWordsDummy.cpp
    EngineWordsNetherrealm.cpp
    TraitWords.h
    TraitWords.cpp
    ShareCode.h
    ShareCode.cpp
    ShareIds.h
    ShareIds.cpp
    NameIds.h
    NameIds.cpp
    SeasonData.h
    SeasonData.cpp
    ItemSeason.h
    ItemSeason.cpp
)
target_link_libraries(tob_app_ui PUBLIC tob_engine Qt6::Widgets)

# One precompiled header per app library (2026-11-10), as the engine has: the Qt widget headers, json and the standard
# headers most files use, parsed once instead of in each file. Without it every file spent 3-4 s parsing them, and a
# parallel Release build of ~25 such files took 30+ s per file (the check's slow-compile WARN). Only headers that never
# change go here; each file still includes what it uses (the build works without this header).
set(TOB_APP_PCH
    <QApplication> <QCheckBox> <QComboBox> <QDialog> <QFrame> <QHBoxLayout> <QLabel> <QLineEdit> <QMouseEvent>
    <QPainter> <QPainterPath> <QPixmap> <QPushButton> <QRegularExpression> <QScrollArea> <QSpinBox> <QTimer>
    <QToolButton> <QVBoxLayout> <QWidget>
    <nlohmann/json.hpp>
    <algorithm> <cmath> <functional> <map> <set> <vector>)
target_precompile_headers(tob_app_ui PRIVATE ${TOB_APP_PCH})

# The app's own code (main() and its window), as objects that both TorchOfBuilding.exe and tob_app_linkcheck.exe link:
# tools\check.ps1 -Full builds the Release app through the second, so it never replaces TorchOfBuilding.exe (the owner
# may have it open, and the link would fail).
add_library(tob_app_main OBJECT
    main.cpp
    CrashLog.h
    CrashLog.cpp
    MainWindow.h
    MainWindow.cpp
    ConfigCatalog.h
    ConfigCatalog.cpp
    ConfigPage.h
    ConfigPage.cpp
    ConfigWords.cpp
    PositionBox.h
    PositionBox.cpp
    RangeMap.h
    RangeMap.cpp
    AreaPage.h
    AreaPage.cpp
    DefenceGlance.h
    DefenceGlance.cpp
    DummyPage.h
    DummyPage.cpp
    HoverChip.h
    HoverChip.cpp
    VersionChanges.h
    VersionChanges.cpp
    SummaryPage.h
    SummaryPage.cpp
    SettingsDialog.h
    SettingsDialog.cpp
    Feedback.h
    Feedback.cpp
    TranslationReport.h
    TranslationReport.cpp
    MainWindowAutoDps.cpp
    MainWindowSettings.cpp
    MainWindowBuilds.cpp
    BuildBrowser.h
    BuildBrowser.cpp
    VersionsDialog.h
    VersionsDialog.cpp
    MainWindowVersions.cpp
    MainWindowSeason.cpp
    ReadOnlyGuard.h
    ReadOnlyGuard.cpp
    MainWindowFeedback.cpp
    MainWindowGameItems.cpp
    BuildLinks.h
    BuildLinks.cpp
    LinkHandler.h
    LinkHandler.cpp
    MainWindowLinks.cpp
    FeedbackCheck.h
    FeedbackCheck.cpp
    Updater.h
    Updater.cpp
    MainWindowUpdate.cpp
    UpdaterCheck.cpp
    window_check.h
    window_check.cpp
    window_check_builds.cpp
    window_check_config.cpp
    window_check_controls.cpp
    window_check_dummy.cpp
    window_check_import.cpp
    window_check_language.cpp
    window_check_language.h
    window_check_language_results.cpp
    window_check_loadouts.cpp
    window_check_netherrealm.cpp
    window_check_notes.cpp
    window_check_reload.cpp
    window_check_autodps.cpp
    window_check_results.cpp
    window_check_settings.cpp
    window_check_start.cpp
    window_check_season.cpp
    window_check_summary.cpp
    window_check_themes.cpp
    window_check_undo.cpp
    window_check_upgrades.cpp
    window_check_versions.cpp
    window_check_wording.cpp
    window_check_keywords.cpp
)
target_link_libraries(tob_app_main PUBLIC tob_app_ui Qt6::Network)
target_precompile_headers(tob_app_main PRIVATE ${TOB_APP_PCH})
if(WIN32)
    target_link_libraries(tob_app_main PUBLIC dwmapi)   # dark title bars
endif()
# Shown in the window title, so testers' screenshots say which build they used.
target_compile_definitions(tob_app_main PRIVATE TOB_VERSION="${PROJECT_VERSION}-alpha")
# The feedback Worker's address (worker/README.md): bug reports and opted-in build uploads. An empty one
# (-DTOB_FEEDBACK_URL=) hides those features; the environment variable TOB_FEEDBACK_URL overrides it at run time.
set(TOB_FEEDBACK_URL "https://tob-feedback.torchofbuilding.workers.dev" CACHE STRING "Address of the feedback Worker")
target_compile_definitions(tob_app_main PRIVATE TOB_FEEDBACK_URL="${TOB_FEEDBACK_URL}")
# TLI Companion's short build links (app/BuildLinks.h): Import share code or link, and Share as link. Empty hides
# both; the environment variable TOB_BUILDLINK_URL overrides it at run time (the window check's stand-in server).
set(TOB_BUILDLINK_URL "https://tlicompanion.com" CACHE STRING "Address of TLI Companion's build link API")
target_compile_definitions(tob_app_main PRIVATE TOB_BUILDLINK_URL="${TOB_BUILDLINK_URL}")
# The community Discord's invite link (docs/discord-setup.md): Help -> Join the Discord. Empty hides it.
set(TOB_DISCORD_URL "https://discord.gg/t8htdDwbqK" CACHE STRING "Invite link of the TorchOfBuilding Discord server")
target_compile_definitions(tob_app_main PRIVATE TOB_DISCORD_URL="${TOB_DISCORD_URL}")

qt_add_executable(TorchOfBuilding)
target_link_libraries(TorchOfBuilding PRIVATE tob_app_main)
set_target_properties(TorchOfBuilding PROPERTIES WIN32_EXECUTABLE ON)
# App icon (source: icon/TorchOfBuilding.svg): the exe's icon on Windows, and every window's.
if(WIN32)
    target_sources(TorchOfBuilding PRIVATE TorchOfBuilding.rc)
endif()
qt_add_resources(TorchOfBuilding app_icon PREFIX "/" FILES
    icon/TorchOfBuilding_16.png icon/TorchOfBuilding_24.png icon/TorchOfBuilding_32.png icon/TorchOfBuilding_48.png
    icon/TorchOfBuilding_64.png icon/TorchOfBuilding_128.png icon/TorchOfBuilding_256.png)

# The same code linked to another file, only for the checks (not shipped, not built unless asked for).
add_executable(tob_app_linkcheck EXCLUDE_FROM_ALL)
target_link_libraries(tob_app_linkcheck PRIVATE tob_app_main)

# The app's words in other languages (Lang.h): app/lang/<code>.ts, edited with Qt Linguist, built into both. After a change
# to a tr() text: cmake --build --preset msvc-release --target tob_lupdate, then translate what is new in the .ts.
set(TOB_LANGUAGES zh_CN ru)
if(Qt6LinguistTools_FOUND)
    list(TRANSFORM TOB_LANGUAGES REPLACE "(.+)" "${CMAKE_CURRENT_SOURCE_DIR}/lang/\\1.ts" OUTPUT_VARIABLE tob_ts)
    qt_add_lrelease(TS_FILES ${tob_ts} QM_FILES_OUTPUT_VARIABLE tob_qm)
    # Qt's own words (the buttons of its dialogs), from the Qt installed.
    foreach(code ${TOB_LANGUAGES})
        set(qt_words "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_${code}.qm")
        if(EXISTS "${qt_words}")
            list(APPEND tob_qm "${qt_words}")
        endif()
    endforeach()
    foreach(qm ${tob_qm})
        get_filename_component(alias "${qm}" NAME)
        set_source_files_properties("${qm}" PROPERTIES QT_RESOURCE_ALIAS "${alias}")
    endforeach()
    foreach(app TorchOfBuilding tob_app_linkcheck)
        qt_add_resources(${app} app_lang PREFIX "/lang" FILES ${tob_qm})
    endforeach()
    # No guesses: lupdate would give a new text the words another window has for the same English one ("Active", 2026-12-26).
    # Only the translated files: a tr() elsewhere is not in the .ts until its tab's turn comes.
    add_custom_target(tob_lupdate COMMAND Qt6::lupdate -no-obsolete -locations none -disable-heuristic sametext -disable-heuristic similartext
        Keywords.cpp SettingsDialog.cpp TranslationReport.cpp GearView.cpp Editors.cpp GearPicker.cpp NewItemWizard.cpp CraftDialog.cpp CraftBoard.cpp
        CraftUndo.cpp CraftBase.cpp CraftBlend.cpp DpsAsk.cpp DpsStrip.cpp ModDps.cpp Searchable.cpp SkillBoard.cpp SkillCard.cpp SkillPicker.cpp
        MainWindow.cpp MainWindowAutoDps.cpp MainWindowFeedback.cpp MainWindowGameItems.cpp MainWindowLinks.cpp MainWindowUpdate.cpp MainWindowBuilds.cpp MainWindowVersions.cpp MainWindowSeason.cpp VersionsDialog.cpp VersionChanges.cpp BuildBrowser.cpp BuildFiles.cpp
        DefenceGlance.cpp LoadoutBar.cpp GameItemsDialog.cpp BuildLinks.cpp Feedback.cpp Updater.cpp
        HeroEditor.cpp HeroBoard.cpp TraitWords.cpp TalentEditor.cpp PrismDialog.cpp PrismBoard.cpp PrismCard.cpp SlateEditor.cpp SlateModDps.cpp PactEditor.cpp PactGives.cpp FollowerEditor.cpp ConfigCatalog.cpp ConfigPage.cpp ConfigWords.cpp PositionBox.cpp RangeMap.cpp AreaPage.cpp
        NotesPage.cpp SummaryPage.cpp EngineWordsSheet.cpp EngineWordsCalcs.cpp EngineWordsUpgrades.cpp EngineWordsDummy.cpp
        NetherrealmPage.cpp NetherrealmPanel.cpp MobTable.cpp VoidChartWindow.cpp EngineWordsNetherrealm.cpp
        DummyPage.cpp UpgradesPage.cpp UpgradeCard.cpp UpgradeRules.cpp UpgradeMoreCards.cpp -ts ${tob_ts}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" VERBATIM)
else()
    message(WARNING "Qt LinguistTools not found: the app's own words stay in English.")
endif()
set_target_properties(tob_app_linkcheck PROPERTIES WIN32_EXECUTABLE ON)
# Where each function is in the Release exe, in a .map beside it: package.ps1 keeps a release's, for tools/crash_where.py.
if(MSVC)
    foreach(app TorchOfBuilding tob_app_linkcheck)
        target_link_options(${app} PRIVATE $<$<CONFIG:Release>:/MAP>)
    endforeach()
elseif(UNIX)
    target_link_libraries(tob_app_main PUBLIC ${CMAKE_DL_LIBS})
endif()

# Headless crafter check (not shipped): QT_QPA_PLATFORM=offscreen tob_craft_selftest <data dir> [area ...], one file per
# area (craft_selftest.h)
qt_add_executable(tob_craft_selftest
    craft_selftest.h
    craft_selftest.cpp
    craft_selftest_builds.cpp
    craft_selftest_season.cpp
    craft_selftest_keywords.cpp
    craft_selftest_gear.cpp
    craft_selftest_hero.cpp
    craft_selftest_import.cpp
    craft_selftest_mods.cpp
    craft_selftest_pacts.cpp
    craft_selftest_prices.cpp
    craft_selftest_skills.cpp
    craft_selftest_slates.cpp
    craft_selftest_talents.cpp
    craft_selftest_undo.cpp
    craft_selftest_upgrades.cpp
    craft_selftest_moreupgrades.cpp
)
target_link_libraries(tob_craft_selftest PRIVATE tob_app_ui)
target_precompile_headers(tob_craft_selftest PRIVATE ${TOB_APP_PCH})
