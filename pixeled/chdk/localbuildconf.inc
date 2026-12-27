# Stripped CHDK build configuration for Pixeled on Canon IXUS 30 / SD200 (1.00k)
# Copy to chdk_src/localbuildconf.inc (done automatically by chdk/build_chdk.sh).

PLATFORM=ixus30_sd200
PLATFORMSUB=100k

# Allow Homebrew arm-none-eabi-gcc 13.x (CHDK's default check stops at GCC 11)
DISABLE_GCC_VERSION_CHECK=1

# Strip heavy unused subsystems to maximize free VxWorks RAM & keep DISKBOOT.BIN tiny
OPT_PTP=
OPT_DEBUGGING=
OPT_UBASIC=
OPT_LUA=
OPT_LUA_IOLIB=
OPT_LUA_OSLIB=
OPT_LUA_STRLIB=
OPT_GAMES=
OPT_GAME_REVERSI=
OPT_GAME_OTHELLO=
OPT_GAME_SOKOBAN=
OPT_GAME_CONNECT4=
OPT_GAME_MASTERMIND=
OPT_GAME_TETRIS=
OPT_CURVES=
OPT_EDGEOVERLAY=
OPT_TEXTREADER=
OPT_CALENDAR=
OPT_FILE_BROWSER=
OPT_MD_DEBUG=
OPT_WARNINGS=
