# Noto Sans KR

Noto Sans KR Regular, version 2.004, by Google and Adobe: https://fonts.google.com/noto/specimen/Noto+Sans+KR
(SIL Open Font License 1.1, `OFL.txt`).

It is the game text's and the menus' Korean font on Linux, iOS and Android when no Switch font was imported and the
system has none the app can use (runtime/hle/pl.c, runtime/ui/i18n.mm). `NotoSansKR-Regular-Subset.ttf` is the
weight 400 instance of Google Fonts' TrueType `NotoSansKR[wght].ttf`, subset to every Hangul syllable and jamo,
Korean's symbols (KS X 1001, no Hanja), Latin, punctuation and full-width forms, without layout tables or hinting
(`tools/make_kr_font.py`): the game's font engine wants TrueType outlines, not the CFF of the Noto Sans CJK that
Android and most Linux systems carry. It is the same file as LAS Recomp's (peiikai/LASRecomp#1105).
