# Preserve object order, compile patched copies after codegen and refuse drift.
if(REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
  foreach(unit IN ITEMS 213 238)
    set(input_file "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}/ufc3_recomp.${unit}.cpp")
    set(output_file "${CMAKE_CURRENT_BINARY_DIR}/fighter_boot.${unit}.cpp")
    list(FIND REXGLUE_ENTRYPOINT_GENERATED_SOURCES "${input_file}" idx)
    if(idx LESS 0)
      message(FATAL_ERROR "Unknown guest source list. Review fighter heap hooks.")
    endif()
    add_custom_command(OUTPUT "${output_file}"
      COMMAND "${CMAKE_COMMAND}" "-DINPUT=${input_file}" "-DUNIT=${unit}" "-DOUTPUT=${output_file}"
              -P "${CMAKE_CURRENT_LIST_DIR}/fighter_overlay.cmake"
      DEPENDS ufc3_codegen "${input_file}" "${CMAKE_CURRENT_LIST_DIR}/fighter_overlay.cmake"
      VERBATIM)
    list(REMOVE_AT REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${idx})
    list(INSERT REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${idx} "${output_file}")
    set_source_files_properties("${output_file}" PROPERTIES COMPILE_OPTIONS "${REXGLUE_RECOMP_OPTIONS}")
  endforeach()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
# Preserve object order, compile patched copies after codegen and refuse drift.
if(REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
  foreach(unit IN ITEMS 116 129 138 195 48 63 9 92)
    set(input_file "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}/ufc3_recomp.${unit}.cpp")
    set(output_file "${CMAKE_CURRENT_BINARY_DIR}/entry_edits.${unit}.cpp")
    list(FIND REXGLUE_ENTRYPOINT_GENERATED_SOURCES "${input_file}" idx)
    if(idx LESS 0)
      message(FATAL_ERROR "Unknown guest source list. Review fighter heap hooks.")
    endif()
    add_custom_command(OUTPUT "${output_file}"
      COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_LIST_DIR}/entry_edits.py" "${input_file}" "${output_file}"
      DEPENDS ufc3_codegen "${input_file}" "${CMAKE_CURRENT_LIST_DIR}/entry_edits.py" "${CMAKE_CURRENT_LIST_DIR}/entry_edits.json"
      VERBATIM)
    list(REMOVE_AT REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${idx})
    list(INSERT REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${idx} "${output_file}")
    set_source_files_properties("${output_file}" PROPERTIES COMPILE_OPTIONS "${REXGLUE_RECOMP_OPTIONS}")
  endforeach()
endif()
