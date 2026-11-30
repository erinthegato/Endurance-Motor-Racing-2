// Career: the pit-lane reporter after the race. Three questions picked by how the race went; each answer
// is built ad-lib style from two sections (a start and an ending, each humble, confident or fiery).
// The reporter is voiced (DATA/sfx/iv_<line>.raw, ElevenLabs, tools/radio/make_reporter_voice.py); the
// answers are text. The tone nudges the team's reputation a little.
#include "game.h"
#include <cstdio>
#include <cstring>
#include <string>

static const u32 WHITE = RGBA(255, 255, 255), DIM = RGBA(175, 185, 200), ACC = RGBA(255, 150, 40), GOLD = RGBA(255, 215, 70), INK = RGBA(20, 20, 20);

namespace {
enum Outcome { OUT_WIN, OUT_PODIUM, OUT_POINTS, OUT_BACK, OUT_DNF };
enum Tone { HUMBLE, CONFIDENT, FIERY };

struct Question {
    const char* voice;            // DATA/sfx/iv_<voice>.raw
    const char* text;             // the subtitle (what she says)
    const char* a[3];             // the start of the answer: humble, confident, fiery
    const char* b[3];             // its ending
};

const Question Q_RESULT[5] = {
    {"q_win", "What a drive! Talk us through that win.",
     {"Huge credit to the whole team,", "The car was mega from start to finish,", "Honestly, nobody could touch us today,"},
     {"this one is for everyone back at the factory.", "and we managed the gap all the way to the flag.", "and there's plenty more where that came from."}},
    {"q_podium", "A podium finish today. Are you happy with that result?",
     {"Yes, the team deserves this one,", "It's a strong result for us,", "Happy, but I came here to win,"},
     {"and we'll keep chipping away.", "and the pace was right there all day.", "so the top step is next."}},
    {"q_points", "Solid points on the board. Where did the race go for you?",
     {"We kept it clean and brought it home,", "The pace was there in the long runs,", "We lost too much time in traffic,"},
     {"and points are what count in a long season.", "and the strategy put us in the fight.", "and that cost us a much bigger result."}},
    {"q_back", "A tough afternoon out there. What went wrong?",
     {"We just didn't have the pace today,", "The car came alive late in the race,", "Honestly, it was a mess from the start,"},
     {"so we'll learn from it and come back stronger.", "so there are positives to take away.", "and we need answers before the next round."}},
    {"q_dnf", "Your race ended early. What happened?",
     {"It's a shame for the whole crew,", "We were on a good run until then,", "That one really hurts,"},
     {"they worked so hard all week.", "and the pace shows what we can do.", "and I'm not leaving without answers."}},
};
const Question Q_RAIN = {"q_rain", "The conditions changed a lot today. How hard was it out there?",
     {"It was tricky to find the grip,", "We judged the conditions well,", "It was absolute chaos out there,"},
     {"so I just tried to stay on the road.", "and the tyre calls were spot on.", "and some drivers were way out of line."}};
const Question Q_LONG = {"q_long", "Hours behind the wheel. How are you feeling physically?",
     {"Tired, but the team kept me going,", "I feel good, the training paid off,", "Exhausted, but I'd go again right now,"},
     {"and my team-mates were brilliant too.", "and I could have done another stint.", "because this is what we live for."}};
const Question Q_TEAM = {"q_team", "How was the work from the team in the pits?",
     {"The crew were fantastic all day,", "The stops were quick and clean,", "Some stops were good, some weren't,"},
     {"I can't thank them enough.", "and that's where we gained time.", "and we have to tighten that up."}};
const Question Q_NEXT = {"q_next", "Looking ahead to the next round, what's the plan?",
     {"We'll take it one race at a time,", "We're going there to fight at the front,", "We go there to win, nothing less,"},
     {"and keep improving as a team.", "and I like our chances.", "and everyone should know it."}};

const char* REACT_VOICE[3] = {"r_good", "r_bold", "r_down"};
const char* REACT_TEXT[3] = {"Great stuff.", "Bold words!", "Fair enough. Chin up."};
}   // namespace

// ------------------------------------------------------------------ starting it
void Game::interviewBegin() {
    // (the race is still loaded: what happened in it)
    const Car& me = race.player();
    int pos = race.classPosition(me);
    iv.outcome = me.rel.retired ? OUT_DNF : (pos == 1 ? OUT_WIN : (pos <= 3 ? OUT_PODIUM : (pos <= 8 ? OUT_POINTS : OUT_BACK)));
    iv.pos = pos;
    iv.rain = race.wet > 0.3f || race.rain > 0.3f;
    float hours = race.set.eventHours > 0 ? race.set.eventHours : TRACKS[race.set.track].hours;
    iv.longRace = race.set.raceMin > 0 && hours >= 6;
    snprintf(iv.track, sizeof iv.track, "%s", TRACKS[race.set.track].name);
    // the three questions: the result, then the conditions / the length / the team, then the next round
    iv.q[0] = iv.outcome;
    iv.q[1] = iv.rain ? 5 : (iv.longRace ? 6 : 7);
    iv.q[2] = 8;
    iv.step = 0; iv.phase = 0; iv.row = 0; iv.pick[0] = iv.pick[1] = 0; iv.t = 0; iv.rep = 0;
    iv.tones[0] = iv.tones[1] = iv.tones[2] = 0; iv.asked2 = false;
    sound::voice("iv_hello");
}

static const Question& ivQuestion(int k) {
    if (k < 5) return Q_RESULT[k];
    return k == 5 ? Q_RAIN : (k == 6 ? Q_LONG : (k == 7 ? Q_TEAM : Q_NEXT));
}

// ------------------------------------------------------------------ the buttons
// phase 0: she asks (the voice line); 1: building the answer; 2: her reaction; step 3: the goodbye
void Game::updateInterview(float dt, const Pad& p, int dx, int dy, bool ok) {
    iv.t += dt;
    auto ask = [&]() { iv.asked2 = true; iv.phase = 0; iv.t = 0; iv.row = 0; iv.pick[0] = iv.pick[1] = 1; sound::voice((std::string("iv_") + ivQuestion(iv.q[iv.step]).voice).c_str()); };
    if (iv.step >= 3) {
        // the goodbye: X / O on to the career screen
        if ((ok || pressed(p, &Pad::circle) || pressed(p, &Pad::start)) && iv.t > 0.6f) {
            career.reputation += iv.rep;
            career.save(eraSave("career", career.cls));
            screen = SCR_CAREER; careerPage = 0; sel = 0; t = 0;
        }
        return;
    }
    if (iv.phase == 0) {
        // the hello, then the question; X skips her talking
        if (!iv.asked2 && ((iv.t > 0.3f && !sound::voiceBusy()) || ok || iv.t > 5)) { ask(); return; }
        if (iv.asked2 && ((iv.t > 0.4f && !sound::voiceBusy()) || (ok && iv.t > 0.1f) || iv.t > 8)) { iv.phase = 1; iv.t = 0; }
        return;
    }
    if (iv.phase == 1) {
        iv.row = (iv.row + dy + 2) % 2;
        if (dx) iv.pick[iv.row] = (iv.pick[iv.row] + dx + 3) % 3;
        // touch: tap a section's left / right half to step it, the answer line to give it
        if (p.touches > 0 && prev.touches == 0) {
            float x = p.tx[0], y = p.ty[0];
            for (int r = 0; r < 2; r++) if (y >= 136 + r * 34 && y < 166 + r * 34) { iv.row = r; iv.pick[r] = (iv.pick[r] + (x < SCREEN_W / 2 ? 2 : 1)) % 3; }
            if (y >= 208 && y < 240) ok = true;
        }
        if (ok) {
            // her reaction: two fiery sections -> bold words; a bad day answered humbly -> chin up; else great stuff
            int fiery = (iv.pick[0] == FIERY) + (iv.pick[1] == FIERY), humble = (iv.pick[0] == HUMBLE) + (iv.pick[1] == HUMBLE);
            bool bad = iv.outcome >= OUT_BACK;
            iv.react = fiery == 2 ? 1 : (bad && humble >= 1 ? 2 : 0);
            // reputation: gracious on a bad day, or hyped after a win, earns a little; fiery after a bad day costs
            if (bad && fiery >= 1) iv.rep -= 1;
            else if ((bad && humble == 2) || (iv.outcome == OUT_WIN && fiery >= 1) || (iv.step == 2 && humble + fiery == 0)) iv.rep += 1;
            if (iv.rep > 2) iv.rep = 2;
            if (iv.rep < -2) iv.rep = -2;
            iv.tones[iv.step] = iv.pick[0] * 3 + iv.pick[1];
            snprintf(iv.said, sizeof iv.said, "%s %s", ivQuestion(iv.q[iv.step]).a[iv.pick[0]], ivQuestion(iv.q[iv.step]).b[iv.pick[1]]);
            sound::voice((std::string("iv_") + REACT_VOICE[iv.react]).c_str());
            iv.phase = 2; iv.t = 0;
        }
        return;
    }
    // phase 2: her reaction, then the next question (or the goodbye)
    if ((iv.t > 0.5f && (!sound::voiceBusy() || ok)) || iv.t > 4.0f) {
        iv.step++;
        if (iv.step >= 3) { iv.t = 0; sound::voice("iv_bye"); return; }
        ask();
    }
}

// ------------------------------------------------------------------ the screen
void Game::drawInterview() {
    gfx::beginFrame(RGBA(10, 12, 18));
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr); gfx::set2DTransform(0, 0, 1);
    // the press pen: a dark wall of sponsor boards, a floor, the light from one side
    for (int i = 0; i < 12; i++) gfx::drawFill2D(0, i * 14.0f, SCREEN_W, 14, RGBA(22 + i * 2, 26 + i * 2, 38 + i * 2));
    for (int k = 0; k < 8; k++) {
        float x = k * 64.0f - 8;
        static const u32 BOARD[4] = {RGBA(200, 40, 40), RGBA(30, 70, 160), RGBA(240, 190, 40), RGBA(40, 140, 90)};
        gfx::drawFill2D(x, 20, 58, 30, (BOARD[k % 4] & 0x00FFFFFFu) | 0x60000000u);
        gfx::drawFill2D(x, 74, 58, 30, (BOARD[(k + 2) % 4] & 0x00FFFFFFu) | 0x50000000u);
    }
    gfx::drawFill2D(0, 168, SCREEN_W, SCREEN_H - 168, RGBA(14, 16, 22, 255));
    // the header
    gfx::drawFill2D(0, 0, SCREEN_W, 18, RGBA(200, 24, 30, 235));
    R.font.draw(8, 1, "POST-RACE INTERVIEW", WHITE, 0.8f);
    char b[160];
    static const char* OUT[5] = {"Winner", "Podium", "Points", "Classified", "Retired"};
    if (iv.outcome == 4) snprintf(b, sizeof b, "%s  -  Retired", iv.track);
    else snprintf(b, sizeof b, "%s  -  P%d in class  (%s)", iv.track, iv.pos, OUT[iv.outcome]);
    R.font.drawRight(SCREEN_W - 8, 3, b, WHITE, 0.6f);
    // the reporter's lower third and what she says
    gfx::drawFill2D(14, 30, 8, 52, RGBA(200, 24, 30));
    gfx::drawFill2D(22, 30, SCREEN_W - 36, 52, RGBA(16, 20, 30, 230));
    R.font.draw(30, 32, "PIT LANE REPORTER", RGBA(255, 120, 110), 0.56f);
    const char* says = "";
    if (iv.step >= 3) says = "Thanks for your time, and good luck at the next round.";
    else if (iv.phase == 2) says = REACT_TEXT[iv.react];
    else if (iv.asked2) says = ivQuestion(iv.q[iv.step]).text;
    else says = "Hi! Have you got a minute for the broadcast?";
    R.font.draw(30, 46, says, WHITE, 0.78f);
    if (sound::voiceBusy() && ((int)(iv.t * 6) & 1)) gfx::drawFill2D(SCREEN_W - 30, 36, 6, 6, RGBA(255, 120, 110));   // talking
    for (int k = 0; k < 3; k++)                          // the three questions
        gfx::drawFill2D(30 + k * 12, 72, 9, 4, k < iv.step ? RGBA(255, 150, 40) : (k == iv.step && iv.step < 3 ? WHITE : RGBA(70, 74, 84)));
    if (iv.phase == 2 && iv.step < 3) {
        snprintf(b, sizeof b, "You: \"%s\"", iv.said);
        R.font.drawCentre(SCREEN_W / 2, 100, b, RGBA(200, 210, 225), 0.62f);
    }
    if (iv.step < 3 && iv.phase == 1) {
        // the answer, ad-lib: two sections, each humble / confident / fiery
        const Question& q = ivQuestion(iv.q[iv.step]);
        static const char* TONE[3] = {"HUMBLE", "CONFIDENT", "FIERY"};
        static const u32 TONEC[3] = {RGBA(120, 200, 255), RGBA(120, 230, 140), RGBA(255, 120, 80)};
        R.font.draw(20, 120, "YOUR ANSWER", ACC, 0.6f);
        for (int r = 0; r < 2; r++) {
            float y = 136 + r * 34;
            bool on = iv.row == r;
            gfx::drawFill2D(14, y, SCREEN_W - 28, 30, on ? RGBA(255, 150, 40, 230) : RGBA(30, 36, 50, 220));
            const char* txt = r == 0 ? q.a[iv.pick[0]] : q.b[iv.pick[1]];
            R.font.draw(22, y + 2, r == 0 ? "START" : "ENDING", on ? INK : DIM, 0.5f);
            R.font.drawRight(SCREEN_W - 22, y + 2, TONE[iv.pick[r]], on ? INK : TONEC[iv.pick[r]], 0.5f);
            snprintf(b, sizeof b, "<  %s  >", txt);
            R.font.drawCentre(SCREEN_W / 2, y + 13, b, on ? INK : WHITE, 0.7f);
        }
        snprintf(b, sizeof b, "\"%s %s\"", q.a[iv.pick[0]], q.b[iv.pick[1]]);
        float sc = 0.62f, w = R.font.width(b, sc);
        if (w > SCREEN_W - 24) sc *= (SCREEN_W - 24) / w;
        gfx::drawFill2D(14, 208, SCREEN_W - 28, 30, RGBA(16, 20, 30, 230));
        R.font.drawCentre(SCREEN_W / 2, 216, b, GOLD, sc);
        R.font.drawCentre(SCREEN_W / 2, 252, "UP/DOWN section   LEFT/RIGHT change   X answer", DIM, 0.62f);
    } else if (iv.step >= 3) {
        snprintf(b, sizeof b, "Team reputation %s%d", iv.rep >= 0 ? "+" : "", iv.rep);
        R.font.drawCentre(SCREEN_W / 2, 150, b, iv.rep > 0 ? RGBA(120, 230, 140) : (iv.rep < 0 ? RGBA(255, 120, 80) : DIM), 1.0f);
        R.font.drawCentre(SCREEN_W / 2, 252, "X continue", DIM, 0.66f);
    } else R.font.drawCentre(SCREEN_W / 2, 252, "X skip", DIM, 0.62f);
    gfx::setBlend(false); gfx::setDepthTest(true);
    finishFrame();
}
