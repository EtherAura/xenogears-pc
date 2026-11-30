/* regionaltest.c's caption checks, inside its per-clip loop. They quote the
 * captions (../subtitles.inc). */
   /* Editorial omissions and long-ending routing are independent of both
    * audio toggles. Exercise actual spoken cue positions in every mode. */
   if (disc==1 && clip==1) { /* lines the 2026-10 voice-activity filter dropped */
    regionalMovieFrame(300);
    CHECK(regionalCaption(1) && !strcmp(regionalCaption(1),"Let us join together."));
    CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"If we become one..."));
   }
   if (disc==1 && clip==5) {
    regionalMovieFrame(465);
    CHECK(regionalCaption(1) && !strcmp(regionalCaption(1),"Alice!"));
    CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"Sis!"));
    /* Sound captions: the dialogue alone where no sound is captioned, the
     * voice alone from level 1, nothing at level 0. */
    CHECK(regionalCaptionWith(1,2) && !strcmp(regionalCaptionWith(1,2),"Alice!"));
    regionalMovieFrame(10);
    CHECK(!regionalCaption(1) && !regionalCaption(2) && !regionalCaptionWith(1,0));
    CHECK(regionalCaptionWith(1,1) && !strcmp(regionalCaptionWith(1,1),"[screams]"));
    CHECK(regionalCaptionWith(2,2) && !strcmp(regionalCaptionWith(2,2),"[screams]"));
    CHECK(!regionalCaption(3)); /* tracks are 1 and 2 */
    /* The settings: track 0-2, levels 0-2; a 3 or 4 of (no
     * cutscene_sound_captions yet) is 1 or 2 with all sounds. */
    settingsSetInt("cutscene_subtitles",4);
    CHECK(regionalSubtitlesEnabled()==2 && regionalSoundCaptions()==2);
    regionalSetSoundCaptions(1);CHECK(regionalSoundCaptions()==1 && regionalSubtitlesEnabled()==2);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"[screams]"));
    regionalSetSoundCaptions(0);CHECK(!regionalSubtitle());
    regionalSetSubtitles(5);CHECK(regionalSubtitlesEnabled()==0);
   }
   if (disc==1 && clip==2) {
    regionalSetSubtitles(1);regionalMovieFrame(106);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"How ironic."));
    /* A track chosen by the caller (the extras' movie viewer), whatever
     * the setting says. */
    regionalSetSubtitles(0);
    CHECK(!regionalSubtitle() && regionalCaption(1) && !strcmp(regionalCaption(1),"How ironic."));
    CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"How ironic."));
    CHECK(!regionalCaption(0) && !regionalCaption(3));
    CHECK(regionalCaptionWith(1,2) && !strcmp(regionalCaptionWith(1,2),"How ironic.")); /* no sound captioned here */
   }
   if (disc==1 && clip==9) {
    regionalSetSubtitles(1);regionalMovieFrame(501);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"It was you!"));
   }
   if (disc==2 && clip==0) {
    regionalSetSubtitles(2);regionalMovieFrame(4021);
    CHECK(!regionalSubtitle()); /* actual credits, not the later story scene */
    /* The ending song's lyrics only with cutscene_lyrics on, in both tracks. */
    regionalMovieFrame(1660);CHECK(!regionalSubtitle());
    regionalSetLyrics(1);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"~ Run through the cold of the night ~"));
    CHECK(regionalCaption(1) && !strcmp(regionalCaption(1),"~ Run through the cold of the night ~"));
    regionalSetLyrics(0);CHECK(!regionalSubtitle());
   }
   if (disc==1 && clip==6) { /* the invented language: the script's spelling, or the Japanese as spoken */
    regionalMovieFrame(10);
    CHECK(regionalCaption(1) && !strcmp(regionalCaption(1),"Ana haus!"));
    CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"Ana haus!"));
    regionalSetInventedSpoken(1);
    CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"Ran ahas!"));
    CHECK(regionalCaption(1) && !strcmp(regionalCaption(1),"Ana haus!")); /* the US track's is the English voice's */
    regionalMovieFrame(240);CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),"Put down your weapon!"));
    regionalSetInventedSpoken(0);
   }
   if (disc==2 && clip==4) {
    regionalSetSubtitles(1);regionalMovieFrame(3680);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"I envy you two."));
    regionalSetSubtitles(2);regionalMovieFrame(760);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"Can you run?"));
   }
   if (disc==2 && clip==8) {
    regionalSetSubtitles(1);regionalMovieFrame(690);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"Elly...?"));
    regionalSetSubtitles(2);regionalMovieFrame(706);
    CHECK(regionalSubtitle() && !strcmp(regionalSubtitle(),"You..."));
   }
   regionalSetSubtitles(1);
   if(disc==1 && clip==2) {
    regionalMovieFrame(30);CHECK(regionalSubtitle()!=NULL);
    void* world=malloc(regionalPartSize()); regionalPartInit(world);regionalPartSwap(world);
    CHECK(regionalSubtitle()==NULL);regionalPartSwap(world);CHECK(regionalSubtitle()!=NULL);free(world);
    regionalSetSubtitles(2);CHECK(regionalSubtitlesEnabled()==2);
    CHECK(regionalSubtitle()!=NULL && strstr(regionalSubtitle(),"meet you again"));
    regionalMovieFrame(100);CHECK(regionalSubtitle()!=NULL); /* Japanese-only line */
    regionalSetSubtitles(1);CHECK(regionalSubtitle()==NULL);
    regionalSetSubtitles(0);CHECK(regionalSubtitle()==NULL);regionalSetSubtitles(1);
   }
