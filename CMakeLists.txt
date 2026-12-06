cmake_minimum_required(VERSION 3.21)

project(safe-exam-browser VERSION 0.6.1 LANGUAGES C CXX)

set(SEB_COMPATIBILITY_VERSION "3.10.2")
set(SEB_COMPATIBILITY_BUILD_VERSION "3.10.2.0")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

option(SEB_FORCE_QTWEBENGINE "Force the Qt WebEngine backend" OFF)
option(SEB_FORCE_WEBKITGTK "Force the WebKitGTK backend" OFF)
option(SEB_ENABLE_WEBKITGTK_COMPAT "Enable the non-production WebKitGTK compatibility backend" OFF)

if(SEB_FORCE_QTWEBENGINE AND SEB_FORCE_WEBKITGTK)
    message(FATAL_ERROR "SEB_FORCE_QTWEBENGINE and SEB_FORCE_WEBKITGTK cannot be used together.")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Xml PrintSupport DBus)

set(qtwebengine_available FALSE)
find_package(Qt6 QUIET COMPONENTS WebEngineCore WebEngineWidgets)
if(Qt6WebEngineCore_FOUND AND Qt6WebEngineWidgets_FOUND)
    set(qtwebengine_available TRUE)
    find_package(Qt6 REQUIRED COMPONENTS WebChannel)
endif()

set(webkitgtk_available FALSE)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WEBKITGTK QUIET webkit2gtk-4.1 gtk+-3.0)
if(WEBKITGTK_FOUND)
    set(webkitgtk_available TRUE)
endif()
pkg_check_modules(LIBSECRET REQUIRED libsecret-1>=0.19.0)

set(SEB_HAS_QTWEBENGINE 0)
set(SEB_HAS_WEBKITGTK 0)
set(SEB_HAS_LIBSECRET 1)

if(SEB_FORCE_QTWEBENGINE)
    if(NOT qtwebengine_available)
        message(FATAL_ERROR "SEB_FORCE_QTWEBENGINE was requested, but the Qt WebEngine modules are unavailable.")
    endif()
    set(SEB_HAS_QTWEBENGINE 1)
elseif(SEB_FORCE_WEBKITGTK)
    if(NOT webkitgtk_available)
        message(FATAL_ERROR "SEB_FORCE_WEBKITGTK was requested, but webkit2gtk-4.1 and gtk+-3.0 were not found.")
    endif()
    set(SEB_ENABLE_WEBKITGTK_COMPAT ON)
    set(SEB_HAS_WEBKITGTK 1)
elseif(qtwebengine_available)
    set(SEB_HAS_QTWEBENGINE 1)
elseif(SEB_ENABLE_WEBKITGTK_COMPAT AND webkitgtk_available)
    set(SEB_HAS_WEBKITGTK 1)
else()
    message(FATAL_ERROR
        "Qt6 WebEngineCore and WebEngineWidgets are required for production builds. "
        "Install the Qt WebEngine development packages, or explicitly configure "
        "-DSEB_ENABLE_WEBKITGTK_COMPAT=ON for the non-production WebKitGTK compatibility backend.")
endif()

if(SEB_HAS_WEBKITGTK)
    message(WARNING "Building with WebKitGTK compatibility support; this backend is not production-qualified for v1.")
endif()

math(EXPR SEB_HAS_ANY_ENGINE "${SEB_HAS_QTWEBENGINE} | ${SEB_HAS_WEBKITGTK}")

set(SEB_SOURCES
    src/applications/application_factory.cpp
    src/applications/application_manager.cpp
    src/applications/application_window.cpp
    src/applications/external_application.cpp
    src/applications/external_application_instance.cpp
    src/client/client_controller.cpp
    src/client/composition_root.cpp
    src/client/coordinator.cpp
    src/client/notifications/about_notification.cpp
    src/client/notifications/log_notification.cpp
    src/client/notifications/verificator_notification.cpp
    src/client/operations/application_operation.cpp
    src/client/operations/browser_operation.cpp
    src/client/operations/client_operation.cpp
    src/client/operations/client_operation_sequence.cpp
    src/client/operations/shell_operation.cpp
    src/client/responsibilities/browser_responsibility.cpp
    src/client/responsibilities/client_responsibility.cpp
    src/client/responsibilities/shell_responsibility.cpp
    src/communication/hosts/base_host.cpp
    src/communication/hosts/host_object_factory.cpp
    src/communication/proxies/base_proxy.cpp
    src/communication/proxies/client_proxy.cpp
    src/communication/proxies/proxy_factory.cpp
    src/communication/proxies/proxy_object_factory.cpp
    src/communication/proxies/runtime_proxy.cpp
    src/communication/proxies/service_proxy.cpp
    src/configuration/configuration_data/data_mapper.cpp
    src/configuration/configuration_data/data_processor.cpp
    src/configuration/configuration_data/data_validator.cpp
    src/configuration/configuration_data/data_values.cpp
    src/configuration/configuration_data/data_mapping/application_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/audio_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/base_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/browser_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/configuration_file_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/display_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/general_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/input_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/proctoring_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/security_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/server_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/service_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/system_data_mapper.cpp
    src/configuration/configuration_data/data_mapping/user_interface_data_mapper.cpp
    src/configuration/configuration_data/json.cpp
    src/configuration/configuration_repository.cpp
    src/configuration/cryptography/certificate_store.cpp
    src/configuration/cryptography/hash_algorithm.cpp
    src/configuration/cryptography/key_generator.cpp
    src/configuration/cryptography/password_encryption.cpp
    src/configuration/cryptography/public_key_encryption.cpp
    src/configuration/cryptography/public_key_symmetric_encryption.cpp
    src/configuration/data_compression/gzip_compressor.cpp
    src/configuration/data_formats/binary_block.cpp
    src/configuration/data_formats/binary_parser.cpp
    src/configuration/data_formats/binary_serializer.cpp
    src/configuration/data_formats/xml_element.cpp
    src/configuration/data_formats/xml_parser.cpp
    src/configuration/data_formats/xml_serializer.cpp
    src/configuration/data_resources/file_resource_loader.cpp
    src/configuration/data_resources/file_resource_saver.cpp
    src/configuration/data_resources/network_resource_loader.cpp
    src/configuration/sub_stream.cpp
    src/browser/BrowserApplication.cpp
    src/browser/BrowserControl.cpp
    src/browser/BrowserWindow.cpp
    src/browser/Clipboard.cpp
    src/browser/engines/qtwebengine/qt_webengine_profile.cpp
    src/browser/engines/qtwebengine/qt_webengine_provider.cpp
    src/browser/engines/qtwebengine/qt_webengine_view.cpp
    src/browser/engines/webkitgtk/webkitgtk_profile.cpp
    src/browser/engines/webkitgtk/webkitgtk_provider.cpp
    src/browser/engines/webkitgtk/webkitgtk_view.cpp
    src/browser/request_filter.cpp
    src/browser/request_interceptor.cpp
    src/browser/configuration_resource_detector.cpp
    src/browser/filters/rules/regex_rule.cpp
    src/browser/filters/rules/simplified_rule.cpp
    src/browser/engines/engine_factory.cpp
    src/browser/webengine_environment.cpp
    src/app_controller.cpp
    src/runtime/version_restriction_validator.cpp
    src/main.cpp
    src/shell/taskbar/taskbar_service.cpp
    src/shell/taskbar/platform/audio_controller.cpp
    src/shell/taskbar/platform/battery_controller.cpp
    src/shell/taskbar/platform/command_helper.cpp
    src/shell/taskbar/platform/keyboard_controller.cpp
    src/shell/taskbar/platform/network_controller.cpp
    src/ui/taskbar/common/taskbar_button.cpp
    src/ui/taskbar/common/taskbar_popup.cpp
    src/ui/taskbar/controls/application_control.cpp
    src/ui/taskbar/controls/audio_control.cpp
    src/ui/taskbar/controls/battery_control.cpp
    src/ui/taskbar/controls/clock_widget.cpp
    src/ui/taskbar/controls/external_application_control.cpp
    src/ui/taskbar/controls/keyboard_control.cpp
    src/ui/taskbar/controls/network_control.cpp
    src/ui/taskbar/controls/notification_control.cpp
    src/ui/taskbar/controls/raise_hand_control.cpp
    src/ui/taskbar/controls/window_list_popup.cpp
    src/ui/taskbar/taskbar_widget.cpp
    src/ui/runtime_window.cpp
    src/ui/seb_taskbar.cpp
    src/seb_session.cpp
    src/security/linux_kiosk.cpp
    src/security/security_service.cpp
    src/security/session_integrity_store.cpp
    src/server/parser.cpp
    src/server/sanitizer.cpp
    src/server/server_proxy.cpp
    src/browser_window.cpp
)

set(SEB_HEADERS
    src/app_controller.h
    src/runtime/version_restriction_validator.h
    src/applications/application_factory.h
    src/applications/application_manager.h
    src/applications/application_window.h
    src/applications/contracts/application.h
    src/applications/contracts/application_factory.h
    src/applications/contracts/application_window.h
    src/applications/contracts/events/icon_changed_event_handler.h
    src/applications/contracts/events/title_changed_event_handler.h
    src/applications/contracts/events/windows_changed_event_handler.h
    src/applications/contracts/factory_result.h
    src/applications/external_application.h
    src/applications/external_application_instance.h
    src/client/client_context.h
    src/client/client_controller.h
    src/client/composition_root.h
    src/client/contracts/coordinator.h
    src/client/coordinator.h
    src/client/notifications/about_notification.h
    src/client/notifications/log_notification.h
    src/client/notifications/verificator_notification.h
    src/client/operations/application_operation.h
    src/client/operations/browser_operation.h
    src/client/operations/client_operation.h
    src/client/operations/client_operation_sequence.h
    src/client/operations/shell_operation.h
    src/client/responsibilities/browser_responsibility.h
    src/client/responsibilities/client_responsibility.h
    src/client/responsibilities/client_task.h
    src/client/responsibilities/shell_responsibility.h
    src/communication/contracts/data/authentication_response.h
    src/communication/contracts/data/configuration_response.h
    src/communication/contracts/data/connection_response.h
    src/communication/contracts/data/disconnection_message.h
    src/communication/contracts/data/disconnection_response.h
    src/communication/contracts/data/exam_selection_reply_message.h
    src/communication/contracts/data/exam_selection_request_message.h
    src/communication/contracts/data/message.h
    src/communication/contracts/data/message_box_reply_message.h
    src/communication/contracts/data/message_box_request_message.h
    src/communication/contracts/data/password_reply_message.h
    src/communication/contracts/data/password_request_message.h
    src/communication/contracts/data/password_request_purpose.h
    src/communication/contracts/data/reconfiguration_denied_message.h
    src/communication/contracts/data/reconfiguration_message.h
    src/communication/contracts/data/response.h
    src/communication/contracts/data/server_failure_action_reply_message.h
    src/communication/contracts/data/server_failure_action_request_message.h
    src/communication/contracts/data/session_start_message.h
    src/communication/contracts/data/session_stop_message.h
    src/communication/contracts/data/simple_message.h
    src/communication/contracts/data/simple_message_purport.h
    src/communication/contracts/data/simple_response.h
    src/communication/contracts/data/simple_response_purport.h
    src/communication/contracts/events/client_configuration_event_args.h
    src/communication/contracts/events/communication_event_args.h
    src/communication/contracts/events/communication_event_handler.h
    src/communication/contracts/events/exam_selection_reply_event_args.h
    src/communication/contracts/events/exam_selection_request_event_args.h
    src/communication/contracts/events/message_box_reply_event_args.h
    src/communication/contracts/events/message_box_request_event_args.h
    src/communication/contracts/events/password_reply_event_args.h
    src/communication/contracts/events/password_request_event_args.h
    src/communication/contracts/events/reconfiguration_event_args.h
    src/communication/contracts/events/server_failure_action_reply_event_args.h
    src/communication/contracts/events/server_failure_action_request_event_args.h
    src/communication/contracts/events/session_start_event_args.h
    src/communication/contracts/events/session_stop_event_args.h
    src/communication/contracts/hosts/i_client_host.h
    src/communication/contracts/hosts/i_host_object.h
    src/communication/contracts/hosts/i_host_object_factory.h
    src/communication/contracts/hosts/i_runtime_host.h
    src/communication/contracts/hosts/i_service_host.h
    src/communication/contracts/i_communication.h
    src/communication/contracts/i_communication_host.h
    src/communication/contracts/i_communication_proxy.h
    src/communication/contracts/interlocutor.h
    src/communication/contracts/proxies/communication_result.h
    src/communication/contracts/proxies/i_client_proxy.h
    src/communication/contracts/proxies/i_proxy_factory.h
    src/communication/contracts/proxies/i_proxy_object.h
    src/communication/contracts/proxies/i_proxy_object_factory.h
    src/communication/contracts/proxies/i_runtime_proxy.h
    src/communication/contracts/proxies/i_service_proxy.h
    src/communication/hosts/base_host.h
    src/communication/hosts/host_object_factory.h
    src/communication/proxies/base_proxy.h
    src/communication/proxies/client_proxy.h
    src/communication/proxies/proxy_factory.h
    src/communication/proxies/proxy_object_factory.h
    src/communication/proxies/runtime_proxy.h
    src/communication/proxies/service_proxy.h
    src/configuration/Properties/AssemblyInfo.h
    src/configuration/configuration_data/data_mapper.h
    src/configuration/configuration_data/data_processor.h
    src/configuration/configuration_data/data_validator.h
    src/configuration/configuration_data/data_values.h
    src/configuration/configuration_data/data_mapping/application_data_mapper.h
    src/configuration/configuration_data/data_mapping/audio_data_mapper.h
    src/configuration/configuration_data/data_mapping/base_data_mapper.h
    src/configuration/configuration_data/data_mapping/mapping_helpers.h
    src/configuration/configuration_data/data_mapping/browser_data_mapper.h
    src/configuration/configuration_data/data_mapping/configuration_file_data_mapper.h
    src/configuration/configuration_data/data_mapping/display_data_mapper.h
    src/configuration/configuration_data/data_mapping/general_data_mapper.h
    src/configuration/configuration_data/data_mapping/input_data_mapper.h
    src/configuration/configuration_data/data_mapping/proctoring_data_mapper.h
    src/configuration/configuration_data/data_mapping/security_data_mapper.h
    src/configuration/configuration_data/data_mapping/server_data_mapper.h
    src/configuration/configuration_data/data_mapping/service_data_mapper.h
    src/configuration/configuration_data/data_mapping/system_data_mapper.h
    src/configuration/configuration_data/data_mapping/user_interface_data_mapper.h
    src/configuration/configuration_data/json.h
    src/configuration/configuration_data/keys.h
    src/configuration/configuration_repository.h
    src/configuration/contracts/Properties/AssemblyInfo.h
    src/configuration/contracts/app_config.h
    src/configuration/contracts/client_configuration.h
    src/configuration/contracts/cryptography/encryption_parameters.h
    src/configuration/contracts/cryptography/i_certificate_store.h
    src/configuration/contracts/cryptography/i_hash_algorithm.h
    src/configuration/contracts/cryptography/i_key_generator.h
    src/configuration/contracts/cryptography/i_password_encryption.h
    src/configuration/contracts/cryptography/i_public_key_encryption.h
    src/configuration/contracts/cryptography/password_parameters.h
    src/configuration/contracts/cryptography/public_key_parameters.h
    src/configuration/contracts/data_compression/i_data_compressor.h
    src/configuration/contracts/data_formats/format_type.h
    src/configuration/contracts/data_formats/i_data_parser.h
    src/configuration/contracts/data_formats/i_data_serializer.h
    src/configuration/contracts/data_formats/parse_result.h
    src/configuration/contracts/data_formats/serialize_result.h
    src/configuration/contracts/data_resources/i_resource_loader.h
    src/configuration/contracts/data_resources/i_resource_saver.h
    src/configuration/contracts/i_configuration_repository.h
    src/configuration/contracts/load_status.h
    src/configuration/contracts/save_status.h
    src/configuration/contracts/service_configuration.h
    src/configuration/contracts/session_configuration.h
    src/configuration/cryptography/certificate_store.h
    src/configuration/cryptography/hash_algorithm.h
    src/configuration/cryptography/key_generator.h
    src/configuration/cryptography/password_encryption.h
    src/configuration/cryptography/public_key_encryption.h
    src/configuration/cryptography/public_key_symmetric_encryption.h
    src/configuration/data_compression/gzip_compressor.h
    src/configuration/data_formats/binary_block.h
    src/configuration/data_formats/internal_keys.h
    src/configuration/data_formats/binary_parser.h
    src/configuration/data_formats/binary_serializer.h
    src/configuration/data_formats/xml_element.h
    src/configuration/data_formats/xml_parser.h
    src/configuration/data_formats/xml_serializer.h
    src/configuration/data_resources/file_resource_loader.h
    src/configuration/data_resources/file_resource_saver.h
    src/configuration/data_resources/network_resource_loader.h
    src/configuration/sub_stream.h
    src/browser/BrowserApplication.h
    src/browser/BrowserApplicationContext.h
    src/browser/BrowserControl.h
    src/browser/BrowserWindow.h
    src/browser/BrowserWindowContext.h
    src/browser/Clipboard.h
    src/browser/contracts/IBrowserApplication.h
    src/browser/contracts/IBrowserWindow.h
    src/browser/contracts/i_engine_provider.h
    src/browser/contracts/i_webprofile.h
    src/browser/contracts/i_webview.h
    src/browser/engines/qtwebengine/qt_webengine_profile.h
    src/browser/engines/qtwebengine/qt_webengine_provider.h
    src/browser/engines/qtwebengine/qt_webengine_view.h
    src/browser/engines/webkitgtk/webkitgtk_profile.h
    src/browser/engines/webkitgtk/webkitgtk_provider.h
    src/browser/engines/webkitgtk/webkitgtk_view.h
    src/browser/request_filter.h
    src/browser/request_interceptor.h
    src/browser/configuration_resource_detector.h
    src/browser/contracts/download_request.h
    src/browser/filters/rules/i_rule.h
    src/browser/filters/rules/regex_rule.h
    src/browser/filters/rules/simplified_rule.h
    src/browser/engines/engine_factory.h
    src/browser/webengine_environment.h
    src/shell/taskbar/taskbar_model.h
    src/shell/taskbar/platform/audio_controller.h
    src/shell/taskbar/platform/battery_controller.h
    src/shell/taskbar/platform/command_helper.h
    src/shell/taskbar/platform/keyboard_controller.h
    src/shell/taskbar/platform/network_controller.h
    src/shell/taskbar/taskbar_service.h
    src/ui/taskbar/common/taskbar_button.h
    src/ui/taskbar/common/taskbar_popup.h
    src/ui/taskbar/common/taskbar_style.h
    src/ui/taskbar/controls/application_control.h
    src/ui/taskbar/controls/audio_control.h
    src/ui/taskbar/controls/battery_control.h
    src/ui/taskbar/controls/clock_widget.h
    src/ui/taskbar/controls/external_application_control.h
    src/ui/taskbar/controls/keyboard_control.h
    src/ui/taskbar/controls/network_control.h
    src/ui/taskbar/controls/notification_control.h
    src/ui/taskbar/controls/raise_hand_control.h
    src/ui/taskbar/controls/window_list_popup.h
    src/ui/taskbar/taskbar_widget.h
    src/ui/runtime_window.h
    src/ui/seb_taskbar.h
    src/seb_session.h
    src/security/linux_kiosk.h
    src/security/security_service.h
    src/security/session_integrity_store.h
    src/server/contracts/server_response.h
    src/server/data/api.h
    src/server/data/connection_info.h
    src/server/data/exam.h
    src/server/data/instructions.h
    src/server/parser.h
    src/server/sanitizer.h
    src/server/server_proxy.h
    src/browser_window.h
)

qt_add_executable(safe-exam-browser
    ${SEB_SOURCES}
    ${SEB_HEADERS}
    resources.qrc
)

target_include_directories(safe-exam-browser PRIVATE src)
target_compile_options(safe-exam-browser PRIVATE -Wall -Wextra -Wpedantic)
target_precompile_headers(safe-exam-browser PRIVATE src/pch.h)

target_compile_definitions(safe-exam-browser PRIVATE
    SEB_APPLICATION_VERSION="${PROJECT_VERSION}"
    SEB_COMPATIBILITY_VERSION="${SEB_COMPATIBILITY_VERSION}"
    SEB_COMPATIBILITY_BUILD_VERSION="${SEB_COMPATIBILITY_BUILD_VERSION}"
    SEB_HAS_QTWEBENGINE=${SEB_HAS_QTWEBENGINE}
    SEB_HAS_WEBKITGTK=${SEB_HAS_WEBKITGTK}
    SEB_HAS_ANY_ENGINE=${SEB_HAS_ANY_ENGINE}
    SEB_HAS_LIBSECRET=${SEB_HAS_LIBSECRET}
)

target_link_libraries(safe-exam-browser PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::PrintSupport
    Qt6::Network
    Qt6::Xml
    Qt6::DBus
    z
    crypto
)

if(SEB_HAS_QTWEBENGINE)
    target_link_libraries(safe-exam-browser PRIVATE Qt6::WebEngineCore Qt6::WebEngineWidgets Qt6::WebChannel)
endif()

if(SEB_HAS_WEBKITGTK)
    target_include_directories(safe-exam-browser PRIVATE ${WEBKITGTK_INCLUDE_DIRS})
    target_compile_options(safe-exam-browser PRIVATE ${WEBKITGTK_CFLAGS_OTHER})
    target_link_libraries(safe-exam-browser PRIVATE ${WEBKITGTK_LIBRARIES})
endif()

target_include_directories(safe-exam-browser PRIVATE ${LIBSECRET_INCLUDE_DIRS})
target_link_directories(safe-exam-browser PRIVATE ${LIBSECRET_LIBRARY_DIRS})
target_compile_options(safe-exam-browser PRIVATE ${LIBSECRET_CFLAGS_OTHER})
target_link_libraries(safe-exam-browser PRIVATE ${LIBSECRET_LIBRARIES})

include(GNUInstallDirs)

install(TARGETS safe-exam-browser RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS packaging/linux/safe-exam-browser-kiosk DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/linux/safe-exam-browser.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/linux/safe-exam-browser.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)
install(FILES packaging/linux/safe-exam-browser.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES assets/icons/safe-exam-browser.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(FILES assets/icons/64x64/safe-exam-browser.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/64x64/apps)
install(FILES examples/minimal-config.json DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/safe-exam-browser/examples)
