/* about.inc - the About page: tips, credits and licences. The full licence texts are in LICENSES.txt next to the program. Made by Fullban - built with Claude */
#define AB_N 29   /* QR code of https://ko-fi.com/fullban31313 */
static const unsigned long long AB_QR[AB_N] = { 0x1fdce07full,0x1047e241ull,0x1754b75dull,0x174add5dull,0x175d9b5dull,0x10440141ull,0x1fd5557full,0x115900ull,0x7cb107dull,0x11fee31dull,0x73ef5eull,0xb94beaeull,0x636de5aull,0x11f9982dull,0x7c601dbull,0x8f9430bull,0x6071054ull,0x1578ef29ull,0x4b5f469ull,0x8d8a991ull,0x1dfed84dull,0x1f118300ull,0x75e1a7full,0x19114341ull,0x15f60d5dull,0x608e95dull,0xffdcb5dull,0xad07641ull,0x44fcd7full };
static int about_on;
static void ab_line(int y, const char *a, const char *b) { text(56, y, a, 16, 1, 0xFFF4F7FBu, 0, 0); text(300, y, b, 15, 0, 0xFFC9D2DEu, 0, 0); }
static void about_draw(void) { const uint32_t WHT = 0xFFF4F7FBu, BLU = 0xFF4AA8FFu, ORG = 0xFFE07A4Cu, GRY = 0xFFC9D2DEu; for (int i = 0; i < W * H; i++) px[i] = 0xFF0B0C0Eu;
    text(16, 34, "FULLBAN", 24, 1, WHT, 0, 0); text(16 + text_w("FULLBAN ", 24, 1), 34, "DECKS", 24, 1, 0xFF2F7DFFu, 0, 0); text(1264, 32, "Tap to go back", 14, 0, 0xFF9AA6B6u, 2, 0);
    alu(10, 50, 810, 740, 74); int x = 56; text(x, 116, "Made by ", 26, 1, WHT, 0, 0); x += text_w("Made by ", 26, 1); text(x, 116, "Fullban", 26, 1, BLU, 0, 0); x += text_w("Fullban ", 26, 1); text(x, 116, "- built with ", 26, 1, WHT, 0, 0); x += text_w("- built with ", 26, 1); text(x, 116, "Claude", 26, 1, ORG, 0, 0);
    text(56, 156, "Two decks and a mixer for the MPC XL. The MPC stays open behind it.", 16, 0, GRY, 0, 0); text(56, 182, "Stems are split by the MPC's own Stems, on your own unit.", 16, 0, GRY, 0, 0);
    text(56, 250, "WITH THANKS TO", 14, 1, BLU, 0, 0);
    ab_line(290, "stb_truetype, stb_image", "Sean Barrett - MIT"); ab_line(326, "dr_wav, dr_mp3", "David Reid - public domain or MIT-0"); ab_line(362, "Inter typeface", "The Inter Project Authors - SIL Open Font License 1.1"); ab_line(398, "openmpc-pm-shim", "poloq and contributors - MIT"); ab_line(434, "MPC SDK docs", "inMusic - MIT");
    text(56, 480, "The full licences are in LICENSES.txt, in the Decks folder.", 15, 0, GRY, 0, 0);
    text(56, 560, "GOOD TO KNOW", 14, 1, BLU, 0, 0); text(56, 598, "This is a fan-made add-on. It is not made, checked or supported by Akai or inMusic.", 15, 0, GRY, 0, 0); text(56, 624, "Akai, MPC and MPC XL are their owners' names. Save your project before you try new things.", 15, 0, GRY, 0, 0);
    alu(830, 50, 440, 740, 76); text(1050, 112, "Like it?", 28, 1, WHT, 1, 0); text(1050, 148, "Fullban Decks is free. A tip keeps it going.", 16, 0, GRY, 1, 400);
    int c = 340 / (AB_N + 8), s = c * (AB_N + 8), ox = 1050 - s / 2, oy = 190; rect(ox, oy, s, s, 0xFFFFFFFFu); for (int j = 0; j < AB_N; j++) for (int i = 0; i < AB_N; i++) if (AB_QR[j] >> i & 1) rect(ox + (i + 4) * c, oy + (j + 4) * c, c, c, 0xFF000000u);
    text(1050, oy + s + 44, "Scan it with your phone", 18, 1, WHT, 1, 0); text(1050, oy + s + 78, "ko-fi.com/fullban31313", 18, 1, BLU, 1, 0); text(1050, 740, "Cheers, Chris", 18, 1, WHT, 1, 0); }
