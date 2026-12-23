# The games' own AX microcodes: each main.dol named in QILIN_DSP_DOLS has its microcode lifted
# and run on made-up command lists, beside the native one where there is one (dsp_ax_check.cpp).
# Nothing here unless that is set: the microcode is the game's.
set(QILIN_DSP_DOLS "" CACHE STRING "main.dol files whose DSP microcode the tests lift and check")
foreach(dol IN LISTS QILIN_DSP_DOLS)
    get_filename_component(dol_name "${dol}" NAME_WE)
    set(dsp_lifted "${CMAKE_CURRENT_BINARY_DIR}/dsp_test/${dol_name}/dsp_ucode.cpp")
    add_custom_command(OUTPUT "${dsp_lifted}"
        COMMAND qilin-dsp lift "${dol}" -o "${dsp_lifted}"
        DEPENDS qilin-dsp "${dol}" VERBATIM)
    add_executable(qilin_dsp_ax_check_${dol_name} host/tests/dsp_ax_check.cpp "${dsp_lifted}")
    target_link_libraries(qilin_dsp_ax_check_${dol_name} PRIVATE qilin_dsp_core qilin_warnings)
    set_source_files_properties("${dsp_lifted}" PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
    add_test(NAME qilin_dsp_ax_check_${dol_name} COMMAND qilin_dsp_ax_check_${dol_name} "${dol}")
endforeach()
