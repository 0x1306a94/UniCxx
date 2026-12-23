unicxx_add_module(
  NAME demo
  DEPS
    unicxx_mod_network
    unicxx_mod_storage
    unicxx_mod_logger
    nlohmann_json::nlohmann_json
)
