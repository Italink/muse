function(muse_fetch_ffmpeg)
    set(MUSE_FFMPEG_DEPENDENCY_DIR "${CMAKE_BINARY_DIR}/_deps/ffmpeg"
        CACHE PATH "Build-time cache for bundled FFmpeg package")
    set(version "9.1")
    set(package "ffmpeg-${version}-essentials_build")
    set(archive_name "${package}.7z")
    set(sha256 "835b9a733445ba7a56a37a26cf7bde84e2f3ce7da2a8ec984276bb2abb1b922c")
    set(url "https://github.com/GyanD/codexffmpeg/releases/download/${version}/${archive_name}")

    set(archive "${MUSE_FFMPEG_DEPENDENCY_DIR}/${archive_name}")
    set(destination "${MUSE_FFMPEG_DEPENDENCY_DIR}/${package}")
    set(marker "${destination}/.muse-ffmpeg-sha256")
    set(ffmpeg_exe "${destination}/${package}/bin/ffmpeg.exe")
    set(license_dir "${destination}/licenses")

    set(extract_needed TRUE)
    if(EXISTS "${marker}" AND EXISTS "${ffmpeg_exe}"
       AND EXISTS "${license_dir}/FFmpeg-LICENSE"
       AND EXISTS "${license_dir}/FFmpeg-README.txt")
        file(READ "${marker}" previous_hash)
        string(STRIP "${previous_hash}" previous_hash)
        if(previous_hash STREQUAL sha256)
            set(extract_needed FALSE)
        endif()
    endif()

    if(extract_needed)
        file(MAKE_DIRECTORY "${MUSE_FFMPEG_DEPENDENCY_DIR}" "${destination}")
        set(download_needed TRUE)
        if(EXISTS "${archive}")
            file(SHA256 "${archive}" existing_hash)
            if(existing_hash STREQUAL sha256)
                set(download_needed FALSE)
            endif()
        endif()
        if(download_needed)
            message(STATUS "Fetching ${archive_name} for bundled FFmpeg")
            set(temp_archive "${archive}.download")
            file(DOWNLOAD "${url}" "${temp_archive}" EXPECTED_HASH "SHA256=${sha256}"
                TLS_VERIFY ON TIMEOUT 300 INACTIVITY_TIMEOUT 45 STATUS download_status)
            list(GET download_status 0 download_code)
            if(NOT download_code EQUAL 0)
                file(REMOVE "${temp_archive}")
                message(FATAL_ERROR "Cannot fetch ${archive_name}: ${download_status}")
            endif()
            file(RENAME "${temp_archive}" "${archive}")
        endif()

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E tar xf "${archive}" --
                "${package}/bin/ffmpeg.exe"
                "${package}/LICENSE"
                "${package}/README.txt"
            WORKING_DIRECTORY "${destination}"
            RESULT_VARIABLE extract_result
            ERROR_VARIABLE extract_error
        )
        if(NOT extract_result EQUAL 0)
            message(FATAL_ERROR "Cannot extract ${archive_name}: ${extract_error}")
        endif()
        if(NOT EXISTS "${ffmpeg_exe}")
            message(FATAL_ERROR "Extracted archive does not contain ${package}/bin/ffmpeg.exe")
        endif()

        file(MAKE_DIRECTORY "${license_dir}")
        configure_file("${destination}/${package}/LICENSE" "${license_dir}/FFmpeg-LICENSE" COPYONLY)
        configure_file("${destination}/${package}/README.txt" "${license_dir}/FFmpeg-README.txt" COPYONLY)
        file(WRITE "${marker}" "${sha256}")
    endif()

    set(MUSE_BUNDLED_FFMPEG_EXECUTABLE "${ffmpeg_exe}" PARENT_SCOPE)
    set(MUSE_BUNDLED_FFMPEG_LICENSE_DIR "${license_dir}" PARENT_SCOPE)
    set(MUSE_BUNDLED_FFMPEG_VERSION "${version}-essentials_build" PARENT_SCOPE)
    set(MUSE_BUNDLED_FFMPEG_ARCHIVE_SHA256 "${sha256}" PARENT_SCOPE)
endfunction()
