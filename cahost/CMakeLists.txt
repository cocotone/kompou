# Custom action host DLL: embedded in generated MSIs (Binary table "KompouCaHost").
# Licensed 0BSD (see LICENSE); QuickJS/choc license texts are embedded as resources.
set(KOMPOU_SOURCE_DIR ${PROJECT_SOURCE_DIR})
configure_file(cahost.rc.in ${CMAKE_CURRENT_BINARY_DIR}/cahost.rc @ONLY)

add_library(kompou_cahost SHARED CaHost.cpp Native.cpp ConfigEdit.cpp cahost.def ${CMAKE_CURRENT_BINARY_DIR}/cahost.rc)
target_link_libraries(kompou_cahost PRIVATE kompou_quickjs choc msi ole32 oleaut32)
set_target_properties(kompou_cahost PROPERTIES OUTPUT_NAME "kompou-cahost-${KOMPOU_ARCH}")
target_compile_options(kompou_cahost PRIVATE /bigobj)
# Smaller DLL: it is copied into every MSI that uses script custom actions.
target_link_options(kompou_cahost PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)
