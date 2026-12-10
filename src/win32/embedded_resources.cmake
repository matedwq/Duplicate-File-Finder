# Materialize unchanged native Win32 resources from the C++ asset header.
set(DFF_ASSET_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/win32/embedded_images.h")
set(DFF_RESOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/embedded_resources")
file(MAKE_DIRECTORY "${DFF_RESOURCE_DIR}/assets")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DFF_ASSET_HEADER}")
file(SHA256 "${DFF_ASSET_HEADER}" DFF_ASSET_SHA)
if(CMAKE_HOST_WIN32)
  file(WRITE "${DFF_RESOURCE_DIR}/materialize.ps1" [=[
param([string]$Header, [string]$Output)
$ErrorActionPreference = 'Stop'
$source = [IO.File]::ReadAllText($Header)
$items = [regex]::Matches($source, '(?s)inline constexpr char (\w+)\[\] =\s*(.*?);')
if ($items.Count -ne 11) { throw 'Expected eleven embedded images' }
foreach ($item in $items) {
    $name = $item.Groups[1].Value
    $base64 = $item.Groups[2].Value -replace '[\s"]', ''
    $path = if ($name -eq 'app_ico') { 'app.ico' } else { 'assets/' + $name.Replace('_','-') + '.png' }
    [IO.File]::WriteAllBytes([IO.Path]::Combine($Output,$path),[Convert]::FromBase64String($base64))
}
]=])
  execute_process(COMMAND powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass
    -File "${DFF_RESOURCE_DIR}/materialize.ps1" "${DFF_ASSET_HEADER}" "${DFF_RESOURCE_DIR}"
    RESULT_VARIABLE dff_asset_result)
else()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  execute_process(COMMAND "${Python3_EXECUTABLE}" -c [=[
import base64, pathlib, re, sys
header, out = map(pathlib.Path, sys.argv[1:])
items = re.findall(r'inline constexpr char (\w+)\[\] =\s*(.*?);', header.read_text(), re.S)
if len(items) != 11:
    raise RuntimeError("Expected eleven embedded images")
for name, data in items:
    path = "app.ico" if name == "app_ico" else "assets/" + name.replace("_", "-") + ".png"
    (out / path).write_bytes(base64.b64decode(re.sub(r'[\s"]', '', data), validate=True))
]=] "${DFF_ASSET_HEADER}" "${DFF_RESOURCE_DIR}" RESULT_VARIABLE dff_asset_result)
endif()
if(NOT dff_asset_result STREQUAL "0")
  message(FATAL_ERROR "Embedded resource extraction failed: ${dff_asset_result}")
endif()
configure_file(src/win32/app.rc "${DFF_RESOURCE_DIR}/app.rc" @ONLY)
