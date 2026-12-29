idf_component_register(
  SRCS "actions.cpp" "actions_parse.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES bus clock notes pack timers
)
