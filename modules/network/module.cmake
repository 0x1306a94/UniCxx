set(_network_harmony_libs "")
if(OHOS)
  find_library(UNICXX_HMOS_RCP_LIB rcp_c)
  if(UNICXX_HMOS_RCP_LIB)
    list(APPEND _network_harmony_libs "${UNICXX_HMOS_RCP_LIB}")
  else()
    list(APPEND _network_harmony_libs rcp_c)
  endif()
endif()

unicxx_add_module(
  NAME network
  DEPS unicxx_mod_logger
  HARMONY_LIBS ${_network_harmony_libs}
)
