cmake_minimum_required(VERSION 3.25)
project(PaperKite VERSION 0.6.65 LANGUAGES CXX)

include(CTest)
option(LR_WINDOWS "Build the Windows transport and application support" ${WIN32})
option(LR_SIGNALING "Build the portable TLS signaling library" ${LR_WINDOWS})
option(LR_MEDIA "Build the GStreamer endpoint" ${LR_WINDOWS})
option(LR_LINUX_VIEWER "Build the Linux remote desktop viewer" OFF)
option(LR_LINUX_TERMINAL_HOST "Build the interactive Linux terminal receiver" ${LR_LINUX_VIEWER})
set(LR_GST_ROOT "" CACHE PATH "GStreamer MSVC x64 development root")
set(LR_BOOST_INCLUDE "" CACHE PATH "Directory containing boost/asio.hpp")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8 /permissive- /W4 /EHsc)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(lr_core STATIC
    cpp/src/base/Protocol.cpp
    cpp/src/base/Pairing.cpp
    cpp/src/base/WireVideo.cpp
    cpp/src/base/Input.cpp
    cpp/src/base/Quality.cpp
    cpp/src/base/Authorization.cpp
    cpp/src/base/Fec.cpp
    cpp/src/base/DirectTransport.cpp
    cpp/src/media/LatencyLab.cpp)
target_include_directories(lr_core PUBLIC cpp/include)

if(LR_WINDOWS AND (NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "Windows support requires a Windows x64 toolchain")
endif()

if(LR_WINDOWS OR LR_SIGNALING OR LR_LINUX_VIEWER)
    if(NOT LR_BOOST_INCLUDE)
        find_path(LR_BOOST_HEADERS boost/asio.hpp REQUIRED)
        set(LR_BOOST_INCLUDE "${LR_BOOST_HEADERS}")
    endif()
    find_package(OpenSSL 3 REQUIRED COMPONENTS SSL Crypto)
    find_package(Threads REQUIRED)
    add_library(lr_signaling STATIC cpp/src/network/signaling/Identity.cpp cpp/src/network/signaling/Tls.cpp
        cpp/src/network/signaling/Control.cpp cpp/src/network/signaling/Hub.cpp cpp/src/network/signaling/HubWorkspace.cpp
        cpp/src/network/signaling/TurnTls.cpp cpp/src/network/signaling/Proxy.cpp cpp/src/network/signaling/P2pPunch.cpp)
    target_include_directories(lr_signaling SYSTEM PUBLIC "${LR_BOOST_INCLUDE}")
    target_compile_definitions(lr_signaling PUBLIC BOOST_ALL_NO_LIB BOOST_ASIO_NO_DEPRECATED)
    target_link_libraries(lr_signaling PUBLIC lr_core OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
    if(WIN32)
        target_compile_definitions(lr_signaling PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
        target_link_libraries(lr_signaling PUBLIC ws2_32 mswsock)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_library(lr_linux_lan STATIC cpp/src/platform/linux/Lan.cpp)
        target_link_libraries(lr_linux_lan PUBLIC lr_core)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(LR_HOST_KEYRING QUIET IMPORTED_TARGET libsecret-1)
            pkg_check_modules(LR_LINUX_AVAHI QUIET IMPORTED_TARGET avahi-client avahi-glib)
        endif()
        if(LR_HOST_KEYRING_FOUND)
            add_library(lr_linux_profile STATIC cpp/src/platform/linux/Profile.cpp)
            target_link_libraries(lr_linux_profile PUBLIC lr_signaling PkgConfig::LR_HOST_KEYRING)
        endif()
        if(LR_LINUX_AVAHI_FOUND)
            add_library(lr_linux_discovery STATIC cpp/src/platform/linux/LanDiscovery.cpp)
            target_link_libraries(lr_linux_discovery PUBLIC lr_linux_lan PkgConfig::LR_LINUX_AVAHI)
        endif()
    endif()
    if((LR_WINDOWS AND LR_MEDIA) OR (LR_LINUX_TERMINAL_HOST AND CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        add_library(lr_terminal STATIC cpp/src/runtime/terminal/TerminalHost.cpp)
        target_link_libraries(lr_terminal PUBLIC lr_signaling)
        if(WIN32)
            target_sources(lr_terminal PRIVATE cpp/src/platform/windows/Terminal.cpp)
            target_link_libraries(lr_terminal PRIVATE shell32 ole32 advapi32 version)
        else()
            target_sources(lr_terminal PRIVATE cpp/src/platform/linux/Terminal.cpp)
            target_link_libraries(lr_terminal PRIVATE util)
            add_executable(lanremote-terminal-host cpp/src/platform/linux/TerminalMain.cpp)
            target_link_libraries(lanremote-terminal-host PRIVATE lr_terminal lr_linux_lan)
            if(TARGET lr_linux_profile)
                target_compile_definitions(lanremote-terminal-host PRIVATE LR_TERMINAL_KEYRING)
                target_link_libraries(lanremote-terminal-host PRIVATE lr_linux_profile)
            endif()
        endif()
    endif()
endif()

if(LR_WINDOWS)
    add_library(lr_installed_receiver STATIC cpp/src/platform/windows/InstalledReceiver.cpp
        cpp/src/platform/windows/ReceiverPipe.cpp)
    target_include_directories(lr_installed_receiver PUBLIC cpp/include)
    target_compile_definitions(lr_installed_receiver PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_link_libraries(lr_installed_receiver PUBLIC advapi32 shell32 ole32 uuid user32)
    add_executable(PaperKiteReceiverService cpp/src/platform/windows/ReceiverService.cpp)
    target_compile_definitions(PaperKiteReceiverService PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_link_libraries(PaperKiteReceiverService PRIVATE lr_installed_receiver iphlpapi wtsapi32)
    add_library(lr_windows STATIC
        cpp/src/platform/windows/System.cpp
        cpp/src/platform/windows/Discovery.cpp
        cpp/src/platform/windows/Json.cpp
        cpp/src/platform/windows/Tailnet.cpp
        cpp/src/platform/windows/TailnetDiscovery.cpp
        cpp/src/platform/windows/Credentials.cpp
        cpp/src/platform/windows/Network.cpp
        cpp/src/platform/windows/display/Topology.cpp
        cpp/src/platform/windows/display/ScreenLease.cpp
        cpp/src/platform/windows/display/VirtualDisplay.cpp
        cpp/src/platform/windows/display/DriverHealth.cpp
        cpp/src/platform/windows/HostAudioControl.cpp
        cpp/src/platform/windows/Updater.cpp
        cpp/src/platform/windows/CrashHandler.cpp
        cpp/src/platform/windows/DevicePreferences.cpp
        cpp/src/platform/windows/Clipboard.cpp)
    target_include_directories(lr_windows PRIVATE cpp/include/platform/windows/detail)
    target_compile_definitions(lr_windows PRIVATE UNICODE _UNICODE)
    target_link_libraries(lr_windows PUBLIC lr_signaling crypt32 iphlpapi dnsapi ole32 oleaut32 uuid user32 cfgmgr32 shell32 advapi32 windowscodecs wintrust setupapi winhttp dbghelp)
    add_library(lr_desktop STATIC
        cpp/src/platform/windows/desktop/InputInjector.cpp
        cpp/src/platform/windows/desktop/InputWorker.cpp
        cpp/src/platform/windows/desktop/InputEvents.cpp
        cpp/src/platform/windows/desktop/VirtualWindowRouter.cpp
        cpp/src/platform/windows/desktop/SessionChrome.cpp
        cpp/src/platform/windows/desktop/SessionLayout.cpp
        cpp/src/platform/windows/desktop/SessionMenus.cpp
        cpp/src/platform/windows/desktop/SessionMetrics.cpp
        cpp/src/platform/windows/desktop/SessionPaint.cpp
        cpp/src/platform/windows/desktop/SessionButtons.cpp
        cpp/src/platform/windows/desktop/SessionInput.cpp
        cpp/src/platform/windows/desktop/SessionCommands.cpp
        cpp/src/platform/windows/desktop/SessionProcs.cpp
        cpp/src/platform/windows/desktop/SessionThread.cpp
        cpp/src/platform/windows/desktop/SessionWindow.cpp)
    target_include_directories(lr_desktop PRIVATE cpp/include/platform/windows/detail)
    target_compile_definitions(lr_desktop PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    target_link_libraries(lr_desktop PUBLIC lr_core lr_windows advapi32 user32 gdi32 comctl32 dwmapi imm32)
    if(LR_MEDIA)
        if(NOT LR_GST_ROOT)
            message(FATAL_ERROR "Set LR_GST_ROOT to the GStreamer MSVC x64 SDK")
        endif()
        add_library(lr_media STATIC
            cpp/src/media/DeviceCaps.cpp
            cpp/src/media/CodecQuirks.cpp
            cpp/src/media/PrewarmPool.cpp
            cpp/src/media/WinThreadPolicy.cpp
            cpp/src/media/EncoderControl.cpp
            cpp/src/media/IceSdp.cpp
            cpp/src/media/MediaCaps.cpp
            cpp/src/media/DirectVideoBridge.cpp
            cpp/src/media/SessionRecorder.cpp
            cpp/src/media/DataChannelInput.cpp
            cpp/src/media/Endpoint.cpp
            cpp/src/media/PixelTracker.cpp
            cpp/src/media/RegionStream.cpp
            cpp/src/media/HdrCapture.cpp
            cpp/src/media/HdrTonemap.cpp
            cpp/src/media/DxgiDuplicator.cpp
            cpp/src/media/NativeDxgiPresenter.cpp
            cpp/src/media/DirectLan.cpp
            cpp/src/media/DirectLanReceive.cpp
            cpp/src/media/MobileDirectHost.cpp
            cpp/src/media/WasapiLoopback.cpp
            cpp/src/media/MobileUdpFec.cpp
            cpp/src/media/MobileTcpLink.cpp
            cpp/src/media/FastInputChannel.cpp
            cpp/src/media/FastInputSender.cpp)
        target_include_directories(lr_media PRIVATE cpp/include/media/detail)
        set(LR_GST_INCLUDES
            "${LR_GST_ROOT}/include/gstreamer-1.0" "${LR_GST_ROOT}/include/glib-2.0"
            "${LR_GST_ROOT}/lib/glib-2.0/include" "${LR_GST_ROOT}/lib/gstreamer-1.0/include")
        target_include_directories(lr_media SYSTEM PRIVATE "${LR_BOOST_INCLUDE}" ${LR_GST_INCLUDES})
        target_compile_definitions(lr_media PRIVATE GST_USE_UNSTABLE_API BOOST_ALL_NO_LIB BOOST_ASIO_NO_DEPRECATED _WIN32_WINNT=0x0A00)
        foreach(lib IN ITEMS gstreamer-1.0 gstbase-1.0 gstsdp-1.0 gstwebrtc-1.0
                gstvideo-1.0 gstrtp-1.0 gstd3d11-1.0 gstapp-1.0 gobject-2.0 glib-2.0)
            find_library(LR_GST_${lib} NAMES ${lib} PATHS "${LR_GST_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
            target_link_libraries(lr_media PRIVATE "${LR_GST_${lib}}")
        endforeach()
        add_library(lr_dxgi STATIC cpp/src/media/DxgiSurface.cpp)
        target_include_directories(lr_dxgi SYSTEM PRIVATE ${LR_GST_INCLUDES})
        target_compile_definitions(lr_dxgi PRIVATE GST_USE_UNSTABLE_API NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
        target_link_libraries(lr_dxgi PUBLIC lr_core d3d11 dxgi user32
            "${LR_GST_gstreamer-1.0}" "${LR_GST_gstvideo-1.0}" "${LR_GST_gstd3d11-1.0}" "${LR_GST_gobject-2.0}")
        target_link_libraries(lr_media PUBLIC lr_signaling lr_dxgi OpenSSL::Crypto ws2_32 d3dcompiler runtimeobject ole32 uuid winmm gdi32)
        target_compile_definitions(lr_media PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        # 独立解耦的 Windows -> Android 局域网真息屏远控模块（与 lr_runtime 主控核心零耦合）
        add_library(lr_phone_control STATIC
            cpp/src/platform/phonecontrol/PhoneCrypto.cpp
            cpp/src/platform/phonecontrol/PhoneUdp.cpp
            cpp/src/platform/phonecontrol/AdbBootstrap.cpp
            cpp/src/platform/phonecontrol/PhoneDecoder.cpp
            cpp/src/platform/phonecontrol/PhoneAudioPlayer.cpp
            cpp/src/platform/phonecontrol/PhoneAppDrawer.cpp
            cpp/src/platform/phonecontrol/PhoneChrome.cpp
            cpp/src/platform/phonecontrol/PhoneWindow.cpp
            cpp/src/platform/phonecontrol/PhoneClient.cpp)
        target_include_directories(lr_phone_control PUBLIC cpp/include)
        target_include_directories(lr_phone_control PRIVATE cpp/include/platform/phonecontrol/detail)
        target_include_directories(lr_phone_control SYSTEM PRIVATE ${LR_GST_INCLUDES})
        target_compile_definitions(lr_phone_control PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
        target_link_libraries(lr_phone_control PUBLIC lr_dxgi OpenSSL::Crypto ws2_32 dwmapi uxtheme gdi32 d2d1 dwrite ole32 uuid winmm
            "${LR_GST_gstapp-1.0}" "${LR_GST_glib-2.0}")
        add_library(lr_runtime STATIC
            cpp/src/platform/windows/runtime/Account.cpp
            cpp/src/platform/windows/runtime/ClipboardSync.cpp
            cpp/src/platform/windows/runtime/ConnectionJournal.cpp
            cpp/src/platform/windows/runtime/Helpers.cpp
            cpp/src/platform/windows/runtime/HostControl.cpp
            cpp/src/platform/windows/runtime/HostDisplay.cpp
            cpp/src/platform/windows/runtime/HostMedia.cpp
            cpp/src/platform/windows/runtime/HostMobileDirect.cpp
            cpp/src/platform/windows/runtime/HostSession.cpp
            cpp/src/platform/windows/runtime/HostSpecs.cpp
            cpp/src/platform/windows/runtime/HubSignaling.cpp
            cpp/src/platform/windows/runtime/Inbound.cpp
            cpp/src/platform/windows/runtime/InboundTools.cpp
            cpp/src/platform/windows/runtime/InputPermit.cpp
            cpp/src/platform/windows/runtime/MediaPolicy.cpp
            cpp/src/platform/windows/runtime/Pairing.cpp
            cpp/src/platform/windows/runtime/DeviceHardware.cpp
            cpp/src/platform/windows/runtime/DeviceList.cpp
            cpp/src/platform/windows/runtime/Service.cpp
            cpp/src/platform/windows/runtime/ServiceControl.cpp
            cpp/src/platform/windows/runtime/ServiceSession.cpp
            cpp/src/platform/windows/runtime/ViewerControl.cpp
            cpp/src/platform/windows/runtime/ViewerHandshake.cpp
            cpp/src/platform/windows/runtime/ViewerQuality.cpp
            cpp/src/platform/windows/runtime/ViewerSession.cpp
            cpp/src/platform/windows/runtime/ViewerStreams.cpp
            cpp/src/platform/windows/runtime/WorkspaceHub.cpp
            cpp/src/platform/windows/FileTransfer.cpp
            cpp/src/platform/windows/ReceiverFiles.cpp
            cpp/src/platform/windows/RichClipboard.cpp
            cpp/src/platform/windows/WorkspaceText.cpp
            cpp/src/platform/windows/PortMapping.cpp
            cpp/src/platform/windows/PrivacyScreen.cpp
            cpp/src/platform/windows/GamepadHost.cpp
            cpp/src/platform/windows/PreviewSnapshot.cpp
            cpp/src/platform/windows/DevPreviewHost.cpp
            cpp/src/platform/windows/GameLibrary.cpp
            cpp/src/platform/windows/VoiceChannel.cpp)
        target_include_directories(lr_runtime PRIVATE
            cpp/include/platform/windows/detail)
        target_link_libraries(lr_runtime PUBLIC lr_desktop lr_windows lr_media lr_terminal bcrypt wtsapi32)
        add_executable(PaperKiteReceiverAgent cpp/src/platform/windows/ReceiverAgent.cpp
            cpp/src/platform/windows/ReceiverProfile.cpp)
        target_link_libraries(PaperKiteReceiverAgent PRIVATE lr_runtime lr_installed_receiver wtsapi32)
        add_executable(paperkite-cli cpp/src/cli/Main.cpp)
        target_link_libraries(paperkite-cli PRIVATE lr_runtime lr_windows lr_installed_receiver lr_terminal)
    endif()
endif()

if(LR_LINUX_VIEWER)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The Linux viewer requires a Linux toolchain")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LR_GST REQUIRED IMPORTED_TARGET
        gstreamer-1.0 gstreamer-base-1.0 gstreamer-app-1.0 gstreamer-video-1.0
        gstreamer-webrtc-1.0 gstreamer-sdp-1.0 gstreamer-rtp-1.0)
    add_library(lr_media STATIC
        cpp/src/media/DeviceCaps.cpp
        cpp/src/media/CodecQuirks.cpp
        cpp/src/media/EncoderControl.cpp
        cpp/src/media/IceSdp.cpp
        cpp/src/media/MediaCaps.cpp
        cpp/src/media/DirectVideoBridge.cpp
        cpp/src/media/SessionRecorder.cpp
        cpp/src/media/DataChannelInput.cpp
        cpp/src/media/Endpoint.cpp)
    target_include_directories(lr_media PRIVATE cpp/include/media/detail)
    target_compile_definitions(lr_media PRIVATE GST_USE_UNSTABLE_API)
    target_link_libraries(lr_media PUBLIC lr_core PkgConfig::LR_GST)
    add_library(lr_portable_viewer STATIC cpp/src/runtime/controller/Viewer.cpp)
    target_link_libraries(lr_portable_viewer PUBLIC lr_signaling lr_media)
endif()

if(BUILD_TESTING)
    add_subdirectory(cpp/tests)
endif()
