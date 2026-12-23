# $(SOURCE_CONTENT): what a game is compiled from, by content. The Makefile of every port includes it after its OUT, by a link of
# its own (games/<game>/sources.mk), and each rule that makes something in $(OUT) of the checkout's files names it
# (tests/test_sources_by_content.py). The link makes this file part of that game's code (tools/game_code.py, so a change here
# offers its players the update) and takes it along where a game's folder is copied into the work folder.
#
# make goes by the times of files alone, and the code MNG Launcher carries has the time it was committed at. A game built after
# that (with the Launcher before) is newer than all of the new code, so an update to it compiled only the runtime, whose tables
# are written at each build, and kept the graphics layer's objects of the old code: the app said the new version and ran a mix of
# two (found 2026-12-23). So did the five ports whose folder is copied into the work folder: the shared files their links name
# arrived there with their old times. Ocarina of Time has compared the content in its build.py since 2026-11-19, and in Tears of
# the Kingdom's copy a changed file has the time of the copy (build_app.prepare_work).
#
# The file is written only when the content is not what it says, so it is then newer than anything made from other content,
# however old the sources' own times are, also when that make stops half way. A change to a source compiles the game anew.
SOURCE_CONTENT := $(OUT)/source-content.sha256
goal_before_sources := $(.DEFAULT_GOAL)
.PHONY: source-content
$(SOURCE_CONTENT): source-content
	@mkdir -p "$(@D)"
	@find -L Makefile $(wildcard app headless prebuilt runtime third_party zeldaVR) $(SOURCE_CONTENT_TOO) -type f ! -name .DS_Store \
	  ! -path '*/__pycache__/*' -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256 | shasum -a 256 > "$@.now"
	@if cmp -s "$@.now" "$@"; then rm "$@.now"; else mv "$@.now" "$@"; fi
.DEFAULT_GOAL := $(goal_before_sources)
