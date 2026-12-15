#pragma once

namespace pss480 {

// Official Yamaha PSS-480 / PSS-580 100 Factory FM Voices (00..99)
inline constexpr const char* kVoiceNames[100] = {
    "Synth Brass",       "Jazz Organ",        "Pipe Organ 1",      "Piano 1",           "Harpsichord 1",
    "Electric Piano 1",  "Celesta",           "Vibraphone",        "Marimba 1",         "Steel Drum 1",
    "Violin 1",          "Cello",             "Jazz Guitar",       "Rock Guitar 1",     "Wood Bass 1",
    "Trumpet",           "Trombone",          "Horn",              "Soprano Sax",       "Clarinet",
    "Flute",             "Oboe",              "Harmonica",         "Whistle",           "Music Box",
    "Honky-tonk Piano",  "Toy Piano",         "Transistor Organ",  "Tremolo Organ",     "Small Church Org",
    "Funky Clavi",       "Accordion",         "Glockenspiel",      "Hawaiian Guitar",   "Banjo",
    "Bowed Bass",        "Acoustic Guitar",   "Harp",              "Picked Bass",       "Slap Bass",
    "Ukulele",           "Strings",           "Alpenhorn",         "Bagpipe",           "Mute Trumpet",
    "Tenor Sax",         "Jug",               "Panflute",          "Ice Block",         "Reed Organ",
    "Electronic Organ",  "Pipe Organ 2",      "Piano 2",           "Harpsichord 2",     "Electric Piano 2",
    "Glass Celesta",     "Bandoneon",         "Street Organ",      "Synth Bass 1",      "Marimba 2",
    "Steel Drum 2",      "Chimes",            "Tubular Bells",     "Hand Bell",         "Carillon",
    "Synthetic Drum",    "Electric Guitar",   "Rock Guitar 2",     "Fuzz Guitar",       "Electric Bass",
    "Synth Bass 2",      "Brass Ensemble",    "Horn Section",      "Synth Brass 2",     "Alto Sax",
    "Sax Ensemble",      "Recorder",          "Fantasy",           "Cosmic",            "Calliope",
    "Flute Lead",        "Square Lead",       "Sawtooth Lead",     "Synth Lead",        "Electric Lead",
    "Cosmic Lead",       "Metal Lead",        "Attack Pad",        "Metallic Pad",      "Warm Pad",
    "Soft Pad",          "Choir",             "Voice",             "Echo Voice",        "Metal Synth",
    "Pulsation",         "Cyber Sound",       "Sci-Fi",            "Noise",             "Sound Effect"
};

// Official Yamaha PSS-480 Rhythm Styles (00..99)
inline constexpr const char* kRhythmNames[100] = {
    "Rhythm & Blues 1", "Rhythm & Blues 2", "Slow Blues",       "8 Beat 1",         "8 Beat 2",
    "8 Beat 3",         "8 Beat 4",         "8 Beat 5",         "8 Beat 6",         "8 Beat Pop",
    "16 Beat 1",        "16 Beat 2",        "16 Beat 3",        "16 Beat 4",        "16 Beat Funk",
    "Hard Rock 1",      "Hard Rock 2",      "Heavy Metal",      "Pop Rock 1",       "Pop Rock 2",
    "Rock'n Roll 1",    "Rock'n Roll 2",    "Boogie Woogie",    "Twist",            "Shuffle 1",
    "Shuffle 2",        "Slow Rock 1",      "Slow Rock 2",      "Slow Rock 3",      "6/8 Ballad",
    "Disco 1",          "Disco 2",          "Eurobeat",         "Synth Pop 1",      "Synth Pop 2",
    "Dance Pop",        "Electro Funk",     "Hip Hop",          "Reggae 1",         "Reggae 2",
    "Ska",              "Swing 1",          "Swing 2",          "Big Band 1",       "Big Band 2",
    "Jazz Waltz",       "Dixieland",        "Ragtime",          "Country 1",        "Country 2",
    "Bluegrass",        "Bossa Nova 1",     "Bossa Nova 2",     "Samba 1",          "Samba 2",
    "Rumba",            "Beguine",          "Cha-Cha",          "Mambo",            "Salsa",
    "Merengue",         "Calypso",          "Tango 1",          "Tango 2",          "Bolero",
    "Paso Doble",       "Flamenco",         "Beguine 2",        "Habanera",         "Polka 1",
    "Polka 2",          "March 1",          "March 2",          "6/8 March",        "Waltz 1",
    "Waltz 2",          "Viennese Waltz",   "Musette",          "Baroque",          "Minuet",
    "Gospel",           "Soul Ballad",      "Funk 1",           "Funk 2",           "Fusion 1",
    "Fusion 2",         "Latin Rock",       "Afro Cuban",       "Soca",             "Bossa Rock",
    "New Age",          "Techno Pop",       "Acid House",       "Industrial",       "Synth Funk",
    "Fusion Shuffle",   "Arpeggio 1",       "Arpeggio 2",       "Metronome",        "Demo Song"
};

inline constexpr const char* kSynthParamNames[9] = {
    "0: MOD ATTACK",
    "1: CAR ATTACK",
    "2: MOD DECAY",
    "3: CAR DECAY",
    "4: MOD SPECTRUM",
    "5: CAR SPECTRUM",
    "6: WAVE / FB",
    "7: MODULATION",
    "8: TOTAL LEVEL"
};

inline constexpr const char* kRyp7DrumNames[11] = {
    "RIM", "SNR", "CHH", "OHH", "CYM", "CLAP", "TOM H", "TOM M", "TOM L", "KICK", "COWB"
};

inline const char* getVoiceName(int voiceIdx) {
    if (voiceIdx >= 0 && voiceIdx < 100) return kVoiceNames[voiceIdx];
    if (voiceIdx >= 100 && voiceIdx <= 104) {
        static constexpr const char* kUserBanks[5] = {
            "User Bank 1", "User Bank 2", "User Bank 3", "User Bank 4", "User Bank 5"
        };
        return kUserBanks[voiceIdx - 100];
    }
    return "Custom Voice";
}

inline const char* getRhythmName(int rhythmIdx) {
    if (rhythmIdx >= 0 && rhythmIdx < 100) return kRhythmNames[rhythmIdx];
    return "Style";
}

} // namespace pss480
