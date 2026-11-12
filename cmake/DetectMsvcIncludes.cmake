if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(spectrum_include_probe "${CMAKE_BINARY_DIR}/CMakeFiles/SpectrumIncludes")
    file(MAKE_DIRECTORY "${spectrum_include_probe}")
    file(WRITE "${spectrum_include_probe}/probe.h" "\n")
    file(WRITE "${spectrum_include_probe}/probe.cpp" "#include \"probe.h\"\nint spectrum_include_probe;\n")
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" /nologo /utf-8 /showIncludes /c probe.cpp /Foprobe.obj
        WORKING_DIRECTORY "${spectrum_include_probe}"
        OUTPUT_VARIABLE spectrum_include_output
        ERROR_VARIABLE spectrum_include_error
        RESULT_VARIABLE spectrum_include_result
        ENCODING NONE
    )
    # Ninja matches compiler output bytes; locale transcoding corrupts non-ASCII prefixes.
    if(spectrum_include_result EQUAL 0 AND spectrum_include_output MATCHES "(^|\n)([^:\n][^:\n]+:[^:\n]*[^: \n][^: \n]:?[ \t]+)([A-Za-z]:\\\\|\\./|\\.\\\\|/)")
        set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
        set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
        set(CMAKE_C_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
    else()
        message(FATAL_ERROR "Could not detect the MSVC dependency prefix: ${spectrum_include_error}")
    endif()
endif()
