# WuYouDialogs.dll: other programs' open and save dialogs, shown by the file manager (docs/RUST.md).
add_library(wuyou_dialogs MODULE dialogs.cpp picker.cpp dialogs.def dialogs.rc)
target_compile_options(wuyou_dialogs PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/WX;/permissive-;/utf-8;/DUNICODE;/D_UNICODE>")
target_compile_definitions(wuyou_dialogs PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(wuyou_dialogs PRIVATE advapi32 ole32 shell32 user32 uuid)
# beside WuYou.exe: build/win-x64/<Config>/WuYouDialogs.dll
set_target_properties(wuyou_dialogs PROPERTIES OUTPUT_NAME "WuYouDialogs" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
