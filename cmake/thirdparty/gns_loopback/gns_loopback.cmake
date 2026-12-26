# A GNS client socket to a loopback address binds the loopback address.
#
# GNS's OpenUDPSocketBoundToHost (steamnetworkingsockets_socketthread.cpp) opens a client's UDP socket with no local
# address, so it binds 0.0.0.0 (or [::]) on an ephemeral port even when the server is 127.0.0.1, and GNS has no option
# to change that. Windows Defender Firewall asks the user about any program that binds a non-loopback address, so a
# test that connects to 127.0.0.1 from a new build folder put a dialog on the user's screen (Milestone 10 report,
# "Known issues"). This writes a copy of that source file into the build folder with one change: when the remote
# address is loopback, the socket binds the loopback address of the same family. Connections to any other address are
# unchanged, so LAN play still binds every interface. Resources stay untouched; configuring fails loudly if the GNS
# source no longer has the text this replaces.

function(gameengine_patch_gns_loopback_client target gns_dir)
	set(_original "${gns_dir}/src/steamnetworkingsockets/clientlib/steamnetworkingsockets_socketthread.cpp")
	set(_patched_dir "${CMAKE_BINARY_DIR}/_deps/gns_loopback")
	set(_patched "${_patched_dir}/steamnetworkingsockets_socketthread.cpp")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_original}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")

	file(READ "${_original}" _text)
	set(_from [=[	CRawUDPSocketImpl *pRawSock = OpenRawUDPSocketInternal( CRecvPacketCallback( DedicatedBoundSocketCallback, pTempContext ), errMsg, nullptr, &nAddressFamilies );]=])
	set(_to [=[	// GameEngine patch (cmake/thirdparty/gns_loopback): a loopback remote binds the loopback address, so a
	// local connection never binds every interface (and never raises a firewall prompt).
	SteamNetworkingIPAddr addrLocalLoopback;
	addrLocalLoopback.Clear();
	const SteamNetworkingIPAddr *pAddrLocal = nullptr;
	if ( adrRemote.IsLoopback() && !adrRemote.IsMappedIPv4() )
	{
		if ( adrRemote.GetType() == k_EIPTypeV6 )
			addrLocalLoopback.SetIPv6LocalHost( 0 );
		else
			addrLocalLoopback.SetIPv4( 0x7f000001, 0 );
		pAddrLocal = &addrLocalLoopback;
	}
	CRawUDPSocketImpl *pRawSock = OpenRawUDPSocketInternal( CRecvPacketCallback( DedicatedBoundSocketCallback, pTempContext ), errMsg, pAddrLocal, &nAddressFamilies );]=])

	string(FIND "${_text}" "${_from}" _at)
	if(_at EQUAL -1)
		message(FATAL_ERROR "gns_loopback: ${_original} no longer contains the line this patch replaces; update "
			"cmake/thirdparty/gns_loopback/gns_loopback.cmake for this GNS version.")
	endif()
	string(LENGTH "${_from}" _from_length)
	math(EXPR _after "${_at} + ${_from_length}")
	string(SUBSTRING "${_text}" ${_after} -1 _rest)
	string(FIND "${_rest}" "${_from}" _again)
	if(NOT _again EQUAL -1)
		message(FATAL_ERROR "gns_loopback: the line this patch replaces occurs more than once in ${_original}.")
	endif()
	string(REPLACE "${_from}" "${_to}" _text "${_text}")
	# Written only when it changed, so configuring again does not rebuild GNS.
	set(_old "")
	if(EXISTS "${_patched}")
		file(READ "${_patched}" _old)
	endif()
	if(NOT _old STREQUAL _text)
		file(WRITE "${_patched}" "${_text}")
	endif()

	get_target_property(_sources ${target} SOURCES)
	list(TRANSFORM _sources REPLACE "^.*clientlib/steamnetworkingsockets_socketthread\\.cpp$" "${_patched}")
	list(FIND _sources "${_patched}" _found)
	if(_found EQUAL -1)
		message(FATAL_ERROR "gns_loopback: ${target} does not compile steamnetworkingsockets_socketthread.cpp.")
	endif()
	set_target_properties(${target} PROPERTIES SOURCES "${_sources}")
	if(NOT MSVC)
		# GNS's own IPv4MaskToPrefixLen and IPv6MaskToPrefixLen are used only on desktop platforms, so clang warns about
		# them on Android, in this file exactly as in the original.
		set_source_files_properties("${_patched}" TARGET_DIRECTORY ${target} PROPERTIES COMPILE_OPTIONS "-Wno-unused-function")
	endif()
	# The copy's quoted includes ("steamnetworkingsockets_lowlevel.h", "../steamnetworkingsockets_internal.h") are
	# found through the original's folder.
	target_include_directories(${target} PRIVATE "${gns_dir}/src/steamnetworkingsockets/clientlib")
endfunction()
