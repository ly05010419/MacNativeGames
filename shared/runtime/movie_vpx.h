/* The two video formats libvpx decodes for the movie library in the game's files (movie::Decoder): the library's number for
   each, the name a movie file's track has, and libvpx's decoder. Everything else about them is the same, so one place says
   it for every port's movie_host.c.

   VP8 used to be left to the library, whose decoder opens the console's video hardware and stops the program: Mario Kart 8
   Deluxe has two such movies (UI/cmn/movie/DialogMovie.webm and ChgCredits.webm; a player's game ended there in December
   2026, crash 461). tests/test_movie_pacing.py. */
#pragma once
#include <vpx/vp8dx.h>
#include <vpx/vpx_decoder.h>

enum { MOVIE_VP8 = 2, MOVIE_VP9 = 3 };   /* movie::DecoderType */
static inline int movie_is_vpx(int type) { return type == MOVIE_VP8 || type == MOVIE_VP9; }
static inline const char *movie_vpx_name(int type) { return type == MOVIE_VP8 ? "VP8" : "VP9"; }
static inline const char *movie_vpx_mime(int type) { return type == MOVIE_VP8 ? "video/x-vnd.on2.vp8" : "video/x-vnd.on2.vp9"; }
static inline vpx_codec_iface_t *movie_vpx_decoder(int type) { return type == MOVIE_VP8 ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx(); }
