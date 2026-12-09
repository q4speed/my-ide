# Official MIT-licensed standalone adapter, pinned and verified for reproducible bundles.
set(JS_DEBUG_VERSION 1.140.1)
set(JS_DEBUG_ROOT "${CMAKE_BINARY_DIR}/debug/js-debug")
if(NOT EXISTS "${JS_DEBUG_ROOT}/src/dapDebugServer.js")
  file(DOWNLOAD
    "https://github.com/microsoft/vscode-js-debug/releases/download/v${JS_DEBUG_VERSION}/js-debug-dap-v${JS_DEBUG_VERSION}.tar.gz"
    "${CMAKE_BINARY_DIR}/js-debug.tar.gz"
    EXPECTED_HASH SHA256=c72fab31bcbfdce6ad1f42adfd28eff8d4681dd3b03b5e2e6f9e72e6f9927faf
    TLS_VERIFY ON STATUS download_status)
  list(GET download_status 0 download_code)
  if(NOT download_code EQUAL 0)
    message(FATAL_ERROR "JavaScript debugger download failed: ${download_status}")
  endif()
  file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/js-debug.tar.gz" DESTINATION "${CMAKE_BINARY_DIR}/debug")
endif()
