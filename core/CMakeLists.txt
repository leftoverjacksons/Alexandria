add_library(alx_core STATIC
  src/util.c
  src/io_stdio.c
  src/pack.c
  src/search.c
  src/tokens.c
  src/gfx.c
  src/font.c
  src/layout.c
  src/profile.c
  src/ui.c
)
target_include_directories(alx_core PUBLIC include PRIVATE src)
target_link_libraries(alx_core PUBLIC PkgConfig::ZSTD)
