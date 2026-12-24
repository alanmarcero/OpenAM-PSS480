#pragma once

namespace pss480 {

// Official PSS-480 / PSS-580 100 Factory FM Voices (00..99)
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
    "Glass Celesta",     "Bandoneon",         "Street Organ",      "Synth Bass",        "Marimba 2",
    "Steel Drum 2",      "Chimes",            "Tubular Bells",     "Hand Bell",         "Carillon",
    "Synth Tom",         "Timpani",           "Violin 2",          "Rock Guitar 2",     "Tremolo Guitar",
    "Rock Guitar 3",     "Pedal Steel Guitar", "12String Guitar",   "Classic Guitar",    "Mandolin",
    "Sitar",             "Koto",              "Shamisen",          "Jamisen",           "Mute Bass",
    "Electric Bass",     "Wood Bass 2",       "Electric Trumpet",  "Wow Trumpet",       "Tuba",
    "Alto Sax",          "Bass Clarinet",     "Bassoon",           "Recorder",          "Ocarina",
    "Piccolo",           "Samba Whistle",     "Brass Ensemble",    "Woodwind Ensemble", "Human Voice 1",
    "Human Voice 2",     "Human Chorus",      "Kazoo",             "Musical Saw",       "Sine Wave",
};

// Official PSS-480 Rhythm Styles (00..99)
inline constexpr const char* kRhythmNames[100] = {
    "Rhythm & Blues 1", "Rhythm & Blues 2", "Slow Blues",       "Gospel",           "Disco",
    "Rap",              "Safari",           "Fusion 1",         "Fusion 2",         "16Beat 1",
    "16Beat 2",         "Techno Rock 1",    "Techno Rock 2",    "Funk 1",           "Funk 2",
    "Funk 3",           "Funk 4",           "Rock'n' Roll 1",   "Rock'n' Roll 2",   "Rock'n' Roll 3",
    "Rock-a-Ballad",    "Hard Rock",        "Heavy Metal",      "Speed Metal",      "Pop Rock 1",
    "Pop Rock 2",       "Rock Baroque",     "Christmas Rock",   "Oriental Rock",    "Brass Rock",
    "Swing Guitar",     "Swing Piano",      "Swing Organ",      "Swing Vibraphone", "Big Band 1",
    "Big Band 2",       "Big Band 3",       "Big Band (Waltz)", "Modern Jazz",      "Jazz Waltz",
    "5/4 Swing",        "Jazz Ballad",      "Shuffle",          "Boogie Woogie Piano 1", "Boogie Woogie Piano 2",
    "Boogie Woogie Piano 3", "Boogie Big Band 1", "Boogie Big Band 2", "Dixieland Combo",  "Dixieland Banjo",
    "Jazz Baroque",     "Bossa Nova 1",     "Bossa Nova 2",     "Samba 1",          "Samba 2",
    "Samba 3",          "Salsa 1",          "Salsa 2",          "Salsa 3",          "Tango",
    "Habanera",         "Mambo 1",          "Mambo 2",          "Mambo 3",          "Rhumba",
    "Cha-Cha-Cha",      "Conga",            "Merengue",         "Calypso 1",        "Calypso 2",
    "Son Afro",         "Reggae",           "Cuban",            "Beguine",          "Island Folklore",
    "Mariachi",         "Argentine Folklore", "March 1",          "March 2",          "Majestic March",
    "Fanfare",          "Lullaby",          "Baroque",          "Baroque (Waltz)",  "String Quartet",
    "Viennese Waltz",   "Polka",            "Bolero",           "Flamenco",         "Classical Guitar",
    "Ragtime Piano",    "Country",          "Country Piano",    "Country Steel Guitar", "Bluegrass",
    "Street Organ",     "Hawaiian",         "Mandolin Band",    "Chanson",          "Barbershop Quartet",
};

inline constexpr const char* kSynthParamNames[9] = {
    "0: MOD ATTACK",
    "1: CAR ATTACK",
    "2: MOD DECAY",
    "3: CAR DECAY",
    "4: MOD FREQUENCY",
    "5: CAR FREQUENCY",
    "6: FEEDBACK LEVEL",
    "7: MODULATION",
    "8: TOTAL LEVEL"
};

// The firmware never plays waves 6 and 7.
inline constexpr const char* kRyp7DrumNames[11] = {
    "KICK", "SNR", "CHH", "OHH", "RIDE", "CRASH", "WAVE 6", "WAVE 7", "TOM H", "TOM L", "RIM"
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
