cmake_minimum_required(VERSION 3.21)
project(calmag VERSION 0.18.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Svg)
qt_standard_project_setup()
set(CMAKE_AUTORCC ON)

# Everything but main(): shared by the app and the tests.
add_library(calmag_core STATIC
    src/acinfinity.cpp src/acinfinity.h
    src/alerts.cpp src/alerts.h
    src/climate.cpp src/climate.h
    src/days.cpp src/days.h
    src/drive.cpp src/drive.h
    src/ecowitt.cpp src/ecowitt.h
    src/exporter.cpp src/exporter.h
    src/history.cpp src/history.h
    src/light.cpp src/light.h
    src/mix.cpp src/mix.h
    src/mixer.cpp src/mixer.h
    src/net.h
    src/notices.cpp src/notices.h
    src/phone.h
    src/photos.cpp src/photos.h
    src/plan.cpp src/plan.h
    src/planteye.cpp src/planteye.h
    src/platform.h
    src/recording.h
    src/secretstore.h
    src/settingsfile.cpp src/settingsfile.h
    src/tentcheck.cpp src/tentcheck.h
    src/theme.cpp src/theme.h
    src/translator.cpp src/translator.h
    src/vpd.cpp src/vpd.h
)
target_include_directories(calmag_core PUBLIC src)
target_link_libraries(calmag_core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Svg)

if(ANDROID)
    target_sources(calmag_core PRIVATE src/platform_android.cpp src/secretstore_android.cpp)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SECRET REQUIRED IMPORTED_TARGET libsecret-1)
    target_sources(calmag_core PRIVATE src/platform_linux.cpp src/secretstore_linux.cpp)
    target_link_libraries(calmag_core PUBLIC PkgConfig::SECRET)
    # Recognises the plants in photos (see planteye.h); without it the user is asked.
    pkg_check_modules(ONNX IMPORTED_TARGET libonnxruntime)
    if(ONNX_FOUND)
        target_compile_definitions(calmag_core PRIVATE CALMAG_ONNX)
        target_link_libraries(calmag_core PRIVATE PkgConfig::ONNX)
    endif()
endif()

# The desktop's program and the phone's app; an Android build makes the latter.
if(ANDROID)
    set(APPS growtool)
else()
    set(APPS calmag growtool)
endif()
if("calmag" IN_LIST APPS)
    qt_add_executable(calmag src/main.cpp src/resources.qrc)
endif()
if("growtool" IN_LIST APPS)
    qt_add_executable(growtool src/phone.cpp src/phone.qrc)
endif()
# Android wants a number that only grows (0.7.0 → 700).
math(EXPR CALMAG_VERSION_CODE "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
foreach(app ${APPS})
    target_link_libraries(${app} PRIVATE calmag_core)
    # One place for the version
    target_compile_definitions(${app} PRIVATE CALMAG_VERSION="${PROJECT_VERSION}")
    # QML files are loaded from the resources; the deploy step scans them here
    # for the imports to bundle.
    set_target_properties(${app} PROPERTIES QT_QML_ROOT_PATH ${CMAKE_SOURCE_DIR}/src)
endforeach()

if(ANDROID)
    # OpenSSL 3 for https (Qt for Android ships only the backend that loads it).
    set(CALMAG_OPENSSL_DIR "$ENV{HOME}/Android/openssl/current/${ANDROID_ABI}" CACHE PATH "libssl_3.so and libcrypto_3.so")
    set_target_properties(${APPS} PROPERTIES
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 30
        QT_ANDROID_VERSION_NAME ${PROJECT_VERSION}
        QT_ANDROID_VERSION_CODE ${CALMAG_VERSION_CODE}
        QT_ANDROID_EXTRA_LIBS "${CALMAG_OPENSSL_DIR}/libcrypto_3.so;${CALMAG_OPENSSL_DIR}/libssl_3.so")
    # Whether the app's files can be reached over USB debugging (run-as),
    # which bin/deploy-phone needs for a moment to copy the settings.
    option(CALMAG_DEBUGGABLE "Let adb reach the phone app's files" OFF)
    if(CALMAG_DEBUGGABLE)
        set(DEBUGGABLE true)
    else()
        set(DEBUGGABLE false)
    endif()
    # QAndroidService, which the look in the background runs in, is no public part of Qt.
    find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
    target_link_libraries(growtool PRIVATE Qt6::CorePrivate)
    # An app is a library here, which would keep and show all of
    # calmag_core. Only what the phone uses stays: nothing of the photos or
    # the plan's hold on the controller.
    target_link_options(growtool PRIVATE -Wl,--exclude-libs,libcalmag_core.a -Wl,--gc-sections)
    set(PACKAGE_DIR ${CMAKE_BINARY_DIR}/android-package)
    file(REMOVE_RECURSE ${PACKAGE_DIR})
    file(COPY android-phone/res DESTINATION ${PACKAGE_DIR})
    file(COPY android-phone/src DESTINATION ${PACKAGE_DIR})
    configure_file(android-phone/AndroidManifest.xml.in ${PACKAGE_DIR}/AndroidManifest.xml @ONLY)
    set_target_properties(growtool PROPERTIES QT_ANDROID_PACKAGE_SOURCE_DIR ${PACKAGE_DIR})
else()
    include(CTest)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        qt_add_executable(calmag_tests tests/calmag_tests.cpp tests/fakeserver.h src/resources.qrc)
        target_link_libraries(calmag_tests PRIVATE calmag_core Qt6::Test)
        target_compile_definitions(calmag_tests PRIVATE SRC_DIR="${CMAKE_SOURCE_DIR}/src"
            CALMAG_VERSION="${PROJECT_VERSION}")
        add_test(NAME calmag_tests COMMAND calmag_tests)
        qt_add_executable(grow_tests tests/grow_tests.cpp tests/fakecloud.h tests/fakeserver.h src/resources.qrc)
        target_link_libraries(grow_tests PRIVATE calmag_core Qt6::Test)
        add_test(NAME grow_tests COMMAND grow_tests)
        qt_add_executable(check_tests tests/check_tests.cpp tests/fakecloud.h tests/fakeserver.h)
        target_link_libraries(check_tests PRIVATE calmag_core Qt6::Test)
        add_test(NAME check_tests COMMAND check_tests)
        qt_add_executable(drive_tests tests/drive_tests.cpp tests/fakecloud.h tests/fakeserver.h)
        target_link_libraries(drive_tests PRIVATE calmag_core Qt6::Test)
        add_test(NAME drive_tests COMMAND drive_tests)
        qt_add_executable(timeline_tests tests/timeline_tests.cpp tests/planwindow.h src/resources.qrc)
        target_link_libraries(timeline_tests PRIVATE calmag_core Qt6::Test)
        add_test(NAME timeline_tests COMMAND timeline_tests)
        qt_add_executable(photo_tests tests/photo_tests.cpp tests/planwindow.h src/resources.qrc)
        target_link_libraries(photo_tests PRIVATE calmag_core Qt6::Test)
        target_compile_definitions(photo_tests PRIVATE COMPANION="${CMAKE_SOURCE_DIR}/tests/fake-companion.sh")
        add_test(NAME photo_tests COMMAND photo_tests)
        qt_add_executable(layout_tests tests/layout_tests.cpp tests/planwindow.h tests/fakecloud.h tests/fakeserver.h src/resources.qrc)
        target_link_libraries(layout_tests PRIVATE calmag_core Qt6::Test)
        add_test(NAME layout_tests COMMAND layout_tests)
        qt_add_executable(review_tests tests/review_tests.cpp tests/planwindow.h tests/fakeserver.h src/resources.qrc)
        target_link_libraries(review_tests PRIVATE calmag_core Qt6::Test)
        target_compile_definitions(review_tests PRIVATE SRC_DIR="${CMAKE_SOURCE_DIR}/src")
        add_test(NAME review_tests COMMAND review_tests)
        # The phone's window next to the desktop's, for the same numbers.
        qt_add_executable(phone_tests tests/phone_tests.cpp tests/planwindow.h tests/fakecloud.h tests/fakeserver.h
            src/resources.qrc src/phone.qrc)
        target_link_libraries(phone_tests PRIVATE calmag_core Qt6::Test)
        target_compile_definitions(phone_tests PRIVATE SRC_DIR="${CMAKE_SOURCE_DIR}/src")
        add_test(NAME phone_tests COMMAND phone_tests)
        # Pictures of the pages for whoever changes them (bin/look); not a test.
        qt_add_executable(look EXCLUDE_FROM_ALL tests/look.cpp tests/fakecloud.h tests/fakeserver.h src/resources.qrc src/phone.qrc)
        target_link_libraries(look PRIVATE calmag_core Qt6::Test)
        target_compile_definitions(look PRIVATE COMPANION="${CMAKE_SOURCE_DIR}/tests/fake-companion.sh")
    endif()
endif()
