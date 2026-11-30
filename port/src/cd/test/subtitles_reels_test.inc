/* regionaltest.c's checks of the JP ending reels' captions, inside its
 * per-disc loop. They quote the captions (../subtitles.inc). */
  if (disc==2) {
   /* JP streams 0/6 share XA but have different video timelines. Both
    * start with the exchange; only reel 6 has the later story scene. */
   for (int clip=0;clip<=6;clip+=6) {
    regionalMovieBegin(lbaAt(j,jd[0x19]+clip));
    for (int mode=1;mode<=2;mode++) {
     regionalSetSubtitles(mode);regionalMovieFrame(310);
     const char* text=regionalSubtitle();CHECK(text && strstr(text,"What happened?"));
     regionalMovieFrame(4090);text=regionalSubtitle();
     if (clip==6) CHECK(text && strstr(text,mode==1?"help you":"for you"));
     else CHECK(!text); /* never show story dialogue over the credits */
     regionalSetSubtitles(0);CHECK(!regionalSubtitle());
    }
    if (clip==6) { /* the reel's song: its own lyric table, not the dialogue mapping */
     regionalSetSubtitles(1);regionalSetLyrics(1);regionalMovieFrame(1660);
     CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"~ Run through the cold of the night ~"));
     regionalMovieFrame(4000);CHECK(regionalSubtitle() && strstr(regionalSubtitle(),"~ "));
     regionalSetLyrics(0);
    }
    regionalMovieEnd();CHECK(!regionalSubtitle());
   }
   regionalSetSubtitles(1);
  }
