# cmake -DFOLDER=<package folder> -DOUTPUT=<file> -P copy_pack.cmake
# Package Project writes <Game>.pak beside the Windows player; the APK carries that pack alone, as Game.pak.
file(GLOB _packs "${FOLDER}/*.pak")
list(LENGTH _packs _count)
if(NOT _count EQUAL 1)
	message(FATAL_ERROR "Expected one .pak in ${FOLDER}, found ${_count}")
endif()
get_filename_component(_dir "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_dir}")
file(COPY_FILE "${_packs}" "${OUTPUT}" ONLY_IF_DIFFERENT)