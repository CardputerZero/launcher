# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

if(NOT NM OR NOT EMU_BINARY OR NOT APPLAUNCH_LIBRARY)
    message(FATAL_ERROR "NM, EMU_BINARY and APPLAUNCH_LIBRARY are required")
endif()

execute_process(COMMAND ${NM} -D ${APPLAUNCH_LIBRARY}
    OUTPUT_VARIABLE library_symbols
    RESULT_VARIABLE library_result)
if(library_result)
    message(FATAL_ERROR "nm failed for ${APPLAUNCH_LIBRARY}")
endif()
foreach(symbol ui_screensaver_filter_key ui_global_hint_on_key)
    if(NOT library_symbols MATCHES "[0-9A-Fa-f]+[ \t]+T[ \t]+${symbol}")
        message(FATAL_ERROR "${APPLAUNCH_LIBRARY} does not export ${symbol}")
    endif()
endforeach()

execute_process(COMMAND ${NM} ${EMU_BINARY}
    OUTPUT_VARIABLE executable_symbols
    RESULT_VARIABLE executable_result)
if(executable_result)
    message(FATAL_ERROR "nm failed for ${EMU_BINARY}")
endif()
foreach(symbol ui_screensaver_filter_key ui_global_hint_on_key)
    if(executable_symbols MATCHES "[0-9A-Fa-f]+[ \t]+[TtWwVv][ \t]+${symbol}")
        message(FATAL_ERROR "${EMU_BINARY} defines or weak-preempts ${symbol}")
    endif()
endforeach()
