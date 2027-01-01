// Per-session random bot-name generator for LAN dedicated matches.
//
// Mixes natural, varied player-style handles (neutral ~58%) with lean-hinted
// handles (~42%, cycling evenly across all 19 _bot_personality.gsc lean families
// generated into bwded_name_families.inc), blends in the player's bots.txt names
// at a configurable share (default 20%), and enforces IW5's 15-character visible
// name limit (SV_SetUserinfo / ClientCleanName 16-byte buffer).
#pragma once

#include "bwded_name_families.inc"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <process.h>
#endif

namespace bwded {

inline constexpr size_t kMaxIw5NameLen = 15;
inline constexpr size_t kDefaultRosterSize = 64;
inline constexpr size_t kStagedBotsTxtSize = 512;
inline constexpr int kDefaultOwnerNameSharePct = 20;

inline std::string ascii_lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline std::string ascii_upper(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

inline std::string capitalize_word(const std::string& s) {
    if (s.empty()) return s;
    std::string out = s;
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

// Validates a bot name against IW5 ClientCleanName (0x5c3a50), Info_Validate (0x5c3140),
// and bw_lobby_botN pipe-delimited dvar serialization:
//   - 3..15 ASCII chars, at least 2 alphanumerics
//   - Allowed chars: A-Z, a-z, 0-9, '_', '-', '.', single interior ' ', balanced '[TAG]'
//   - Rejects leading/trailing/consecutive spaces, unbalanced/empty/nested brackets,
//     color/control/userinfo-breaking chars ('^', '"', ';', '\\', '|', '{', '}').
inline bool is_valid_bot_name(const std::string& s) {
    if (s.size() < 3 || s.size() > kMaxIw5NameLen) return false;
    if (s.front() == ' ' || s.back() == ' ') return false;

    int alnum_count = 0;
    int bracket_depth = 0;
    int bracket_len = 0;
    bool prev_space = false;

    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            ++alnum_count;
            if (bracket_depth > 0) ++bracket_len;
            prev_space = false;
        } else if (c == ' ') {
            if (prev_space || bracket_depth > 0) return false;
            prev_space = true;
        } else if (c == '[') {
            if (bracket_depth != 0) return false;
            bracket_depth = 1;
            bracket_len = 0;
            prev_space = false;
        } else if (c == ']') {
            if (bracket_depth != 1 || bracket_len < 1 || bracket_len > 5) return false;
            bracket_depth = 0;
            prev_space = false;
        } else if (c == '_' || c == '-' || c == '.') {
            if (bracket_depth > 0) ++bracket_len;
            prev_space = false;
        } else {
            return false;
        }
    }
    if (bracket_depth != 0 || alnum_count < 2) return false;
    return true;
}

struct SplitBotName {
    std::string base_name;
    std::string clantag;
};

// Extracts a real leading CoD clan tag ("[TAG] base" or "[TAG]base") iff:
//   - starts with '[' and closes with ']' after 1..4 pure ASCII alphanumeric chars
//   - optional single space after ']'
//   - stripped base_name still passes is_valid_bot_name() (3..15 chars, >=2 alnums)
// Anything else (5-char tags like "[ALPHA] Bob", trailing tags "Viper [PRO]",
// too-short bases "[DE] a", or non-alnum tags) is left 100% untouched.
inline SplitBotName split_cod_clantag(const std::string& raw_name) {
    SplitBotName out{raw_name, ""};
    if (raw_name.size() < 6 || raw_name[0] != '[') return out;
    const size_t close = raw_name.find(']');
    if (close == std::string::npos || close < 2 || close > 5) return out;
    const std::string tag = raw_name.substr(1, close - 1);
    for (unsigned char c : tag) {
        if (!std::isalnum(c)) return out;
    }
    size_t pos = close + 1;
    if (pos < raw_name.size() && raw_name[pos] == ' ') ++pos;
    if (pos >= raw_name.size()) return out;
    const std::string base = raw_name.substr(pos);
    if (!is_valid_bot_name(base)) return out;
    out.base_name = base;
    out.clantag = tag;
    return out;
}

inline std::string dedup_name_key(const std::string& raw_name, bool t4_mode) {
    if (t4_mode) return ascii_lower(raw_name);
    return ascii_lower(split_cod_clantag(raw_name).base_name);
}

inline int find_lean_family_idx(const char* family_name) {
    if (!family_name) return -1;
    for (int i = 0; i < kLeanFamilyCount; ++i) {
        if (std::string(kLeanFamilyNames[i]) == family_name) return i;
    }
    return -1;
}

inline bool is_ascii_alpha_lo(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// Boundary-aware matcher for short femboy fragments ("fox", "cat", "nya") so intended
// femboy handles ("plush fox", "foxboy", "foxy", "CatboyKevlar", "catgirl", "soft cat",
// "NyaKitten", "[NYA] pawbs") match while ordinary/WW2 custom bots.txt handles
// ("Hellcat", "Wildcat", "Tomcat", "Catapult", "MuddyFoxhole", "Foxtrot", "Foxhound",
// "Tanya", "Anya", "Sonya") NEVER falsely trigger femboy suppression or personality hijack.
inline bool match_short_femboy_frag(std::string_view low, std::string_view frag) noexcept {
    const size_t flen = frag.size();
    size_t pos = 0;
    while ((pos = low.find(frag, pos)) != std::string_view::npos) {
        const bool left_ok = (pos == 0) || !is_ascii_alpha_lo(low[pos - 1]);
        if (left_ok) {
            if (frag == "nya") return true;
            const size_t end = pos + flen;
            const bool right_end = (end >= low.size()) || !is_ascii_alpha_lo(low[end]);
            if (right_end) return true;
            const std::string_view tail = low.substr(end);
            if (tail.starts_with("boy") || tail.starts_with("girl")) return true;
            if (frag == "cat" && (tail[0] == 's' || tail[0] == 'z') &&
                (tail.size() == 1 || !is_ascii_alpha_lo(tail[1]))) {
                return true;
            }
            if (frag == "fox") {
                if (tail[0] == 'y' && (tail.size() == 1 || !is_ascii_alpha_lo(tail[1]))) return true;
                if ((tail.starts_with("ie") || tail.starts_with("es")) &&
                    (tail.size() == 2 || !is_ascii_alpha_lo(tail[2]))) {
                    return true;
                }
            }
        }
        pos += 1;
    }
    return false;
}

// Exact match to _bot_personality.gsc::bot_is_femboy_name(): true iff lowercased name contains
// any of the 7 femboy-family fragments (including the reserved "nasenbluten" owner handle),
// using boundary-aware matching for "fox", "cat", and "nya" to prevent false positives on
// ordinary/WW2 handles like Hellcat, Wildcat, Tomcat, Foxhole, Foxtrot, Foxhound, Tanya.
inline bool is_femboy_name(const std::string& name) {
    const std::string low = ascii_lower(name);
    static constexpr const char* kFemboyExactFrags[] = {
        "uwu", "owo", "_boy", "nasenbluten",
    };
    for (const char* frag : kFemboyExactFrags) {
        if (low.find(frag) != std::string::npos) return true;
    }
    return match_short_femboy_frag(low, "fox") ||
           match_short_femboy_frag(low, "cat") ||
           match_short_femboy_frag(low, "nya");
}

inline bool contains_lean_frag(const std::string& low, const char* frag) {
    if (!frag || !*frag) return false;
    const std::string_view fv(frag);
    if (fv == "fox" || fv == "cat" || fv == "nya") {
        return match_short_femboy_frag(low, fv);
    }
    return low.find(frag) != std::string::npos;
}

// Classify a name into its strongest _bot_personality.gsc lean family (0..kLeanFamilyCount-1),
// or -1 for neutral (no lean fragment matched). Matches _bot_personality.gsc:2525 tolower+substr,
// with femboy-family fragments (including "nasenbluten") strictly taking priority so C++ and GSC
// enforce an exact 1-to-1 binding between femboy names and the femboy personality.
inline int classify_name_family(const std::string& name) {
    if (is_femboy_name(name)) {
        const int fem_idx = find_lean_family_idx("femboy");
        if (fem_idx >= 0) return fem_idx;
    }
    const std::string low = ascii_lower(name);
    int best_fam = -1;
    int best_mult = 0;
    for (size_t i = 0; i < kLeanFragCount; ++i) {
        if (contains_lean_frag(low, kLeanFrags[i].frag)) {
            if (kLeanFrags[i].mult > best_mult) {
                best_mult = kLeanFrags[i].mult;
                best_fam = kLeanFrags[i].family_idx;
            }
        }
    }
    return best_fam;
}

inline std::vector<std::string> parse_bots_txt_lines(const std::string& raw) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    std::istringstream ss(raw);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(line.begin());
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) continue;
        if (!is_valid_bot_name(line)) continue;
        const std::string key = ascii_lower(line);
        if (seen.insert(key).second) out.push_back(line);
    }
    return out;
}

namespace namegen_detail {

// 1. Minimalist lowercase handles (3..7 chars) — real FPS lobby staple.
inline constexpr const char* kShortHandles[] = {
    "kuro", "sable", "vex", "dusk", "nyx", "moth", "ryze", "kael",
    "zeno", "vorn", "haze", "jinx", "sora", "tarn", "mira", "kane",
    "lyra", "voss", "riven", "solis", "nove", "ash", "kevs", "blvk",
    "kage", "drft", "zwei", "fyn", "loux", "milo", "nora", "tove",
    "wren", "yuri", "sven", "falk", "roko", "koda", "juno", "bram",
    "orion", "flint", "slate", "pyre", "stray", "cinder", "velvet", "chrome",
    "quartz", "cobalt", "nickel", "hollow", "static", "ember", "drift", "pulse",
    "shard", "prism", "glint", "spire", "verge", "dread", "frost", "knoll",
};

// 2. Ordinary first names (EU + international, zero lean-frag collisions).
inline constexpr const char* kFirstNames[] = {
    "markus", "tobi", "lukas", "basti", "kevin", "dave", "mitch", "stefan",
    "jan", "nico", "dennis", "marcel", "jonas", "tim", "ben", "chris",
    "mike", "paul", "eric", "max", "leon", "finn", "moritz", "niklas",
    "julian", "fabian", "daniel", "andre", "martin", "simon", "jakob", "marek",
    "piotr", "kuba", "tomek", "dawid", "kamil", "adam", "roman", "igor",
    "anton", "viktor", "oliver", "harry", "jack", "sam", "ryan", "kyle",
    "brad", "greg", "carl", "scott", "sarah", "laura", "anna", "lena",
    "hannah", "sophie", "julia", "clara", "nina", "maya", "tobias", "henrik",
};

// 3. Clean clan tags (2..4 chars, zero lean-frag substrings).
inline constexpr const char* kClanTags[] = {
    "DE", "EU", "PL", "NL", "UK", "AT", "CH", "FR", "SE", "CZ",
    "GER", "NRW", "BER", "BROS", "MW3", "247", "K9", "GG", "OG", "HD",
    "E36", "E46", "MK4", "GTR", "V8", "LAN", "CRT", "144", "60HZ", "PS3",
    "SAS", "TF", "V2", "030", "040", "089", "DIY", "SYS", "NET", "OPS",
    "RIP", "EZ", "GL", "HF", "N1", "M8", "Z7", "B05", "VW", "BMW",
    "H2O2", "C6H6", "LAB", "TAR", "DMSO", "SF6", "PH7", "CO2", "N2", "O2",
};

// 4. Clean spaced phrases guaranteed lean-free (all <=15 chars, zero food, zero lean frags):
inline constexpr const char* kNeutralSpaced[] = {
    "just a guy", "who asked", "my bad bro", "hold my keys", "pls no flash",
    "wrong lobby", "first game on", "touch grass", "skill issue", "left my mouse",
    "2am energy", "barely awake", "send help", "bad wifi", "not my pc",
    "dad on xbox", "check engine", "lost my keys", "no audio", "high ping",
    "alt tabbed", "need sleep", "wrong button", "dog on desk", "my dog died",
    "free elo", "elo no trix", "would stencil", "no aim club", "still loading",
    "playing on tv", "mom called", "brb door", "low battery", "zero recoil",
    "no headphones", "rent is due", "tax write off", "3rd floor", "wet carpet",
    "left knee", "no thoughts", "very normal", "bad decision", "no map sense",
    "forgot to aim", "out of ammo", "missed again", "sorry bro", "open window",
    "wrong spawn", "fix my ping", "old monitor", "cold hands", "last match",
    "desk fan on", "chair squeaks", "on trackpad", "half asleep", "zero clue",
};

// 5. Desk / hardware / car / tool / everyday object handles (zero food).
inline constexpr const char* kDeskObjects[] = {
    "HP LaserJet", "WD40 Spray", "Makita18V", "IKEA Kallax", "Bosch Bohrer",
    "HondaJazz06", "Golf4 TDI", "Civic98", "Opel Corsa", "VW Passat",
    "E46 Coupe", "Nokia3310", "ThinkPad", "GTX 1060", "WinRAR Trial",
    "USB Stick", "HDMI Cable", "Router2011", "DDR3 RAM", "BIOS Update",
    "PDF Viewer", "Alt F4", "TaskMgr", "Ctrl Z", "BlueScreen",
    "404 Error", "DHCP Lease", "PacketLoss", "NetCode", "Parkschein",
    "AldiTalk", "Ibuprofen", "U-Bahn", "S-Bahn", "DHL Paket",
    "Kabelbinder", "Zollstock", "Dyson V8", "Roomba9000", "DeskLamp",
    "CeilingFan", "PowerStrip", "TapeMeasure", "Drywall", "SocketWrench",
    "FuseBox", "KeyFob", "GarageDoor", "SurgeStrip", "CableTray",
    "StudFinder", "HeatGun", "ImpactDrill", "BrakePad", "SparkPlug",
};

// 6. EU / German / Polish / Slavic / regional flavor (zero food, zero slurs).
inline constexpr const char* kRegionalClean[] = {
    "Bierbauch", "Schlafmuetze", "OmaImPanzer", "KarpfenDE", "BobrPL",
    "Dorfkind", "Kreisverkehr", "Baustelle", "Feierabend", "Staubsauger",
    "Kellerkind", "Dachboden", "Schrauber", "Autobahn", "Plattenbau",
    "Kabelsalat", "Pfandflasche", "Dosenpfand", "Traktor99", "Baggerfahrer",
    "Wackelkontakt", "Funkloch", "Bremsklotz", "Kupplung", "Auspuff",
    "Kowalski", "Bogdan PL", "Janusz99", "Sebix PL", "Maluch126",
    "BlyatMobile", "Gopnik94", "Sputnik77", "Lada Niva", "Fietsbel",
    "KlompenNL", "Renault98", "Peugeot206", "Volvo240", "Saab900",
    "SkodaFabia", "DaciaLogan", "Moped88", "Fahrradweg", "Sperrmuell",
    "Hausmeister", "Kleingarten", "Kippfenster", "Wartezimmer", "Rathaus",
    "Balkonien", "Pflasterstein", "Zugausfall", "Stellwerk", "Sackgasse",
};

// 7. ALL CAPS punchy handles / surnames / industrial callsigns.
inline constexpr const char* kCapsWords[] = {
    "KOWALSKI", "SCHMIDT", "VECTRA", "NOTACOP", "BALTIC", "TUNGSTEN",
    "CONCRETE", "DRYWALL", "ASPHALT", "FORKLIFT", "GARAGE", "CONDUIT",
    "TURBINE", "PISTON", "CHASSIS", "CALIBER", "MERCURY", "GRANITE",
    "TITANIUM", "VOLTAGE", "CIRCUIT", "SWITCH", "ANCHOR", "RADAR",
    "SONAR", "COMPASS", "VECTOR", "VERTEX", "PRISM", "COBALT",
    "CARBON", "CHROME", "SOLDER", "STENCIL", "MAGNET", "VALVE",
    "GASKET", "SPINDLE", "RIVET", "SHUTTER", "RELAY", "DIODE",
};

// 8. Dry, non-food adjectives & nouns for occasional two-word combos (diverse separators).
inline constexpr const char* kDryAdjectives[] = {
    "Cold", "Dusty", "Rusty", "Turbo", "Feral", "Wobbly", "Broke", "Mossy",
    "Damp", "Flat", "Odd", "Pale", "Dry", "Tin", "Dim", "Old",
    "Slick", "Bleak", "Blunt", "Dull", "Loose", "Bent", "Hollow", "Spare",
    "Used", "Broken", "Static", "Manual", "Unpaid", "Budget", "Local", "Cheap",
    "Urban", "Stray", "Quiet", "Wired", "Muted", "Mild", "Raw", "Bold",
};

inline constexpr const char* kDryNouns[] = {
    "Engine", "Forklift", "Drywall", "Concrete", "Router", "Socket", "Piston", "Clutch",
    "Bumper", "Fender", "Wrench", "Hammer", "Shovel", "Anvil", "Brick", "Plank",
    "Gravel", "Cable", "Switch", "Fuse", "Motor", "Rotor", "Valve", "Pulley",
    "Turbine", "Magnet", "Sensor", "Radar", "Beacon", "Anchor", "Boiler", "Heater",
    "Cooler", "Vent", "Duct", "Carpet", "Bench", "Shelf", "Locker", "Pigeon",
    "Goose", "Badger", "Moose", "Viper", "Coyote", "Jackal", "Hornet", "Mantis",
    "Crow", "Raven", "Hawk", "Wolf", "Stag", "Bison", "Hound", "Stencil",
};

// 9. Chemistry, odd/interesting molecules, functional groups, elements, tars & formulas.
inline constexpr const char* kChemWords[] = {
    "Ketone", "Aldehyde", "Hydrogen", "Peroxide", "CoalTar", "PineTar", "TarPit",
    "Benzene", "Toluene", "Xylene", "Acetone", "Formalin", "Phenol", "Pyridine",
    "Indole", "Skatole", "Thiol", "Nitrile", "Amide", "Ester", "Azide", "Sulfide",
    "Hydride", "Silane", "Borane", "Naphtha", "Bitumen", "Paraffin", "Kerosene",
    "Glycol", "Glycerol", "Methanol", "Ethanol", "Butanol", "Octane", "Heptane",
    "Pentane", "Butane", "Hexane", "Methane", "Ethylene", "Isoprene", "Styrene",
    "Teflon", "Bakelite", "Epoxy", "Silica", "Alumina", "Calcite", "Pyrite",
    "Galena", "Cinnabar", "Bauxite", "Obsidian", "Bismuth", "Gallium", "Cesium",
    "Rubidium", "Cobalt60", "Tritium", "Deuterium", "Xenon", "Argon", "Krypton",
    "Radon", "Helium3", "Osmium", "Iridium", "Rhodium", "Thallium", "Antimony",
    "Selenium", "Beryllium", "Vanadium", "Niobium", "Hafnium", "Rhenium", "Radium",
    "Thorium", "Putrescine", "Cadaverine", "Squalene", "Terpene", "Limonene",
    "Pinene", "Menthol", "Eugenol", "Vanillin", "Taurine", "Glycine",
    "Dopamine", "Serotonin", "Cortisol", "Histamine", "Melatonin", "Luminol",
    "Malachite", "Sulfur", "Borax", "Potash", "Solvent", "Isomer",
    "Polymer", "Monomer", "Radical", "Valence", "Isotope", "Anion", "Alkaloid",
    "Urea", "Furan", "Aniline", "Oxide", "Chloride", "Bromide", "Fluoride",
    "Cyanide", "Nitride", "Astatine", "Kevlar", "Nylon66", "Resin", "Caustic",
    "Geosmin", "Azulene", "Cubane", "Prismane", "Ferrocene", "Naphthalene",
    "Anthracene", "Hydrazine", "Furfural", "Thiophene", "Quinoline", "Acridine",
    "Luciferin", "Bilirubin", "Chitin", "Lignin", "Dioxane", "Piperidine",
    "Imidazole", "Purine", "Enol", "Imine", "Oxime", "Lactone", "Epoxide",
    "Carbene", "Ylide", "Zwitterion", "Acrolein", "Borazine", "Graphene",
    "Fullerene", "Penguinone", "Resorcinol", "Morpholine", "Xanthine", "Alkane",
    "Alkene", "Alkyne", "Lactam", "Saccharin", "Biphenyl",
};

inline constexpr const char* kChemFormulas[] = {
    "H2O2", "CH4", "NH3", "H2SO4", "NaOH", "NaCl", "CO2", "N2O", "SF6", "C6H6",
    "TiO2", "Fe2O3", "KMnO4", "CuSO4", "AgNO3", "DMSO", "THF", "DMF", "EDTA",
    "PTFE", "HDPE", "PETG", "pH14", "pH0", "LiAlH4", "NaBH4", "HNO3", "HCl",
};

inline constexpr const char* kChemSpaced[] = {
    "coal tar", "pine tar", "tar pit", "raw toluene", "pure acetone",
    "liquid N2", "dry ice", "fuming H2SO4", "dilute NaOH", "pure xenon",
    "molten bismuth", "cold tar", "red sulfur", "white oxide", "acid bath",
    "wet silica", "hot ketone", "lab grade", "pure ethanol", "tar fumes",
};

inline constexpr const char* kChemTags[] = {
    "H2O2", "C6H6", "CH4", "NH3", "NaOH", "SF6", "LAB", "TAR", "PH7", "DMSO", "THF", "O2", "N2", "CO2",
};

// 10. Dedicated unmistakable furry-femboy pool & parts (all classify strictly as "femboy"
//     and frequently stack 2 lean fragments like uwu+cat / nya+fox for 64x-80x archetype pull).
inline constexpr const char* kFemboyCurated[] = {
    "FloofyUwU", "CatboyKevlar", "uwu catboy", "nya foxboy", "fluffy foxboy",
    "soft catboy", "pink catboy", "shy catboy", "silly catboy", "eepy foxboy",
    "smol foxboy", "cute nyaa", "femboy uwu", "furry uwu", "furry owo",
    "astolfo uwu", "felix nya", "pastel uwu", "blush uwu", "pawbs owo",
    "tailwag owo", "boop owo", "plush fox", "kitty nyaa", "mew nyaa",
    "kawaii nya", "headpat nya", "comfy catboy", "puppy_boy", "bunny_boy",
    "skirt_boy", "collar_boy", "pretty_boy", "velvet_boy", "peach_boy",
    "minty_boy", "boba_boy", "mochi_boy", "catboy.exe", "foxboy.exe",
    "uwu.exe", "owo.cfg", "nya.mp3", "catboy irl", "foxboy irl",
    "catboy99", "foxboy98", "nyaa sparklez", "owoBandit", "uwu princess",
    "glitter nya", "cuddle fox", "yip yip fox", "sleepy uwu", "sparkle uwu",
    "thighhigh uwu", "uwu femboy", "owo femboy", "nya femboy", "fluffy uwu",
    "nya catboy", "owo foxboy", "uwu puppy", "nya kitty", "femboy nya",
    "femboy owo", "furry nya", "catgirl uwu", "foxboy uwu", "catboy owo",
};

inline constexpr const char* kFemboyTags[] = {
    "UwU", "OwO", "NYA", "uwu", "owo", "nya", "FOX",
};

inline constexpr const char* kFemboyAdjs[] = {
    "soft", "pink", "shy", "cute", "smol", "eepy", "silly", "fluffy",
    "pastel", "plush", "comfy", "sweet", "fuzzy", "minty", "peach", "sleepy",
};

inline constexpr const char* kFemboyCores[] = {
    "catboy", "foxboy", "kitty", "puppy", "bunny", "pawbs", "floof", "femboy", "furry",
};

inline constexpr const char* kFemboyCues[] = {
    "uwu", "owo", "nya", "nyaa",
};

inline constexpr const char* kFemboyBoyStems[] = {
    "cat", "fox", "puppy", "bunny", "kitty", "fluffy", "pastel", "plush",
    "soft", "pink", "cute", "shy", "eepy", "smol", "skirt", "collar",
    "peach", "mochi", "boba", "pretty", "velvet", "minty", "sweet", "fuzzy",
};

// Tech file extensions & suffixes for .exe / system style.
inline constexpr const char* kTechRoots[] = {
    "aim", "strafe", "ping", "flick", "peek", "slide", "drop", "sync",
    "tick", "frame", "input", "mouse", "driver", "kernel", "shader", "cache",
    "proxy", "socket", "router", "packet", "render", "daemon", "script", "patch",
    "signal", "vector", "matrix", "buffer", "thread", "stream", "module", "servo",
};

inline constexpr const char* kTechExts[] = {
    ".exe", ".dll", ".cfg", ".bat", ".sys", ".bin", ".log", ".tmp",
};

inline constexpr const char* kYears[] = {
    "86", "88", "89", "91", "93", "94", "95", "96", "97", "98", "99",
    "01", "02", "03", "04", "05", "06", "07", "08", "09", "1994", "1997", "1999", "2001", "2003",
};

inline constexpr const char* kRegionSuffixes[] = {
    ".de", ".pl", ".nl", ".uk", ".at", ".eu", "_de", "_pl", "_uk", " DE", " PL", " EU", "HD", "LP",
};

inline constexpr const char* kShortNums[] = {
    "", "", "", "", "7", "9", "11", "13", "21", "42", "55", "64", "77", "86", "88", "91", "98", "99", "07", "09", "2k",
};

inline constexpr const char* kTitlePrefixes[] = {
    "mr ", "lil ", "old ", "dr ", "sgt ", "capt ", "not ", "big ",
};

inline constexpr const char* kGamerPrefixes[] = {
    "iTz", "oG", "Im", "v", "z", "x", "Mr", "Dr",
};

template <size_t N>
inline const char* pick_arr(const char* const (&arr)[N], std::mt19937_64& rng) {
    return arr[static_cast<size_t>(rng() % N)];
}

inline const char* pick_clan_tag(std::mt19937_64& rng, bool t4_mode) {
    const char* tag = pick_arr(kClanTags, rng);
    if (t4_mode && std::string(tag) == "MW3") return "WAW";
    return tag;
}

inline std::string maybe_leet(const std::string& word, std::mt19937_64& rng, int one_in_n = 5) {
    if (one_in_n <= 0 || (rng() % static_cast<uint64_t>(one_in_n)) != 0) return word;
    std::string out = word;
    for (char& c : out) {
        if (c == 'e' || c == 'E') { c = '3'; break; }
        if (c == 'o' || c == 'O') { c = '0'; break; }
        if (c == 'i' || c == 'I') { c = '1'; break; }
        if (c == 'a' || c == 'A') { c = '4'; break; }
    }
    return out;
}

inline std::string format_frag_display(const std::string& frag) {
    if (frag == "ttv") return "TTV";
    if (frag == "yt_") return "YT_";
    if (frag == "afk") return "AFK";
    if (frag == "npc") return "NPC";
    if (frag == "dmr") return "DMR";
    if (frag == "_c4") return "_C4";
    if (frag == "uwu") return "UwU";
    if (frag == "owo") return "OwO";
    if (frag == "xx") return "xX";
    if (frag == "_live") return "_Live";
    if (frag == "_pro") return "_Pro";
    if (frag == "_boy") return "_Boy";
    if (frag == "pro_") return "Pro_";
    if (frag == "kick.") return "Kick.";
    return capitalize_word(frag);
}

inline std::string pick_clean_stem(std::mt19937_64& rng) {
    switch (rng() % 3) {
        case 0: return pick_arr(kShortHandles, rng);
        case 1: return pick_arr(kFirstNames, rng);
        default: return ascii_lower(pick_arr(kDryNouns, rng));
    }
}

// Dedicated generator for the "femboy" lean family so furry-femboy bots are unmistakable
// on the scoreboard (never generic "[TF] Cat77" or "iTzFox77").
inline std::string make_femboy_candidate(int femboy_fam, std::mt19937_64& rng) {
    for (int attempt = 0; attempt < 48; ++attempt) {
        const uint64_t roll = rng() % 100;
        std::string cand;
        if (roll < 42) {
            cand = pick_arr(kFemboyCurated, rng);
        } else if (roll < 60) {
            // Clan tag + furry/cute core: "[UwU] catboy", "[NYA] foxboy", "[OwO] pawbs"
            const std::string tag = pick_arr(kFemboyTags, rng);
            const std::string core = pick_arr(kFemboyCores, rng);
            cand = "[" + tag + "] " + core;
        } else if (roll < 76) {
            // Spaced cute adj + catboy/foxboy: "pastel catboy", "eepy foxboy", "fluffy catboy"
            const std::string adj = pick_arr(kFemboyAdjs, rng);
            const std::string core = (rng() % 2 == 0) ? "catboy" : "foxboy";
            cand = adj + " " + core;
        } else if (roll < 88) {
            // Core + uwu/owo/nya: "catboy uwu", "foxboy nya", "femboy owo", "furry nyaa"
            const std::string core = pick_arr(kFemboyCores, rng);
            const std::string cue = pick_arr(kFemboyCues, rng);
            const uint64_t fmt = rng() % 3;
            if (fmt == 0) cand = core + " " + cue;
            else if (fmt == 1) cand = cue + " " + core;
            else cand = core + "." + cue;
        } else {
            // Cute *_boy or catboy/foxboy + suffix: "skirt_boy", "pastel_boy99", "catboy.de"
            if (rng() % 2 == 0) {
                cand = std::string(pick_arr(kFemboyBoyStems, rng)) + "_boy" +
                       ((rng() % 3 == 0) ? pick_arr(kShortNums, rng) : "");
            } else {
                const std::string base = (rng() % 2 == 0) ? "catboy" : "foxboy";
                const uint64_t tail = rng() % 3;
                if (tail == 0) cand = base + pick_arr(kShortNums, rng);
                else if (tail == 1) cand = base + pick_arr(kTechExts, rng);
                else cand = base + pick_arr(kRegionSuffixes, rng);
            }
        }
        if (!is_valid_bot_name(cand)) continue;
        if (classify_name_family(cand) != femboy_fam) continue;
        return cand;
    }
    return {};
}

// Generates a lean-hinted candidate whose strongest lean family is `fam_idx`,
// using varied real-player templates instead of repetitive Word_Word food pairs.
inline std::string make_lean_candidate(int fam_idx, std::mt19937_64& rng, bool t4_mode = false) {
    if (fam_idx >= 0 && fam_idx < kLeanFamilyCount &&
        std::string(kLeanFamilyNames[fam_idx]) == "femboy") {
        return make_femboy_candidate(fam_idx, rng);
    }
    std::vector<std::string> frags;
    for (size_t i = 0; i < kLeanFragCount; ++i) {
        if (kLeanFrags[i].family_idx == fam_idx) frags.push_back(kLeanFrags[i].frag);
    }
    if (frags.empty()) return {};

    for (int attempt = 0; attempt < 48; ++attempt) {
        const std::string raw_frag = frags[static_cast<size_t>(rng() % frags.size())];
        const std::string disp = format_frag_display(raw_frag);
        const std::string stem = pick_clean_stem(rng);
        const std::string cap_stem = capitalize_word(stem);
        const std::string handle = pick_arr(kShortHandles, rng);
        const std::string first = pick_arr(kFirstNames, rng);
        const std::string num = pick_arr(kShortNums, rng);
        const std::string yr = pick_arr(kYears, rng);

        std::string cand;
        if (raw_frag == "xx") {
            const std::string core = maybe_leet((rng() % 2 == 0) ? handle : cap_stem, rng, 3);
            switch (rng() % 3) {
                case 0: cand = "xX" + core + num + "Xx"; break;
                case 1: cand = "xX_" + core + "_Xx"; break;
                default: cand = "xx " + handle + " xx"; break;
            }
        } else if (raw_frag.back() == '_' || raw_frag.back() == '.') {
            // Prefix fragments: yt_, pro_, kick.
            const std::string partner = (rng() % 2 == 0) ? handle : first;
            cand = ((rng() % 2 == 0) ? raw_frag : disp) + ((rng() % 2 == 0) ? partner : capitalize_word(partner)) + num;
        } else if (raw_frag.front() == '_') {
            // Suffix fragments: _live, _pro, _c4, _boy
            const std::string partner = (rng() % 2 == 0) ? handle : first;
            cand = ((rng() % 2 == 0) ? partner : capitalize_word(partner)) + ((rng() % 2 == 0) ? raw_frag : disp) + num;
        } else {
            // Free-standing lean fragment: spread across 8 authentic player styles.
            const uint64_t style = rng() % 8;
            switch (style) {
                case 0: {
                    // Clan tag style: [TTV] kuro / [AFK] markus / [DMR] voss (when frag fits <=5 chars)
                    if (raw_frag.size() <= 5) {
                        const std::string tag = (rng() % 2 == 0) ? ascii_upper(raw_frag) : disp;
                        cand = "[" + tag + "] " + ((rng() % 2 == 0) ? handle : first);
                    } else {
                        cand = "[" + std::string(pick_clan_tag(rng, t4_mode)) + "] " + raw_frag;
                    }
                    break;
                }
                case 1: {
                    // Spaced lowercase phrase: "tobi afk", "kuro rush", "mr knife", "dr boom"
                    const bool noun_like =
                        (raw_frag == "knife" || raw_frag == "blade" || raw_frag == "boom" ||
                         raw_frag == "nade" || raw_frag == "bomb" || raw_frag == "noob" ||
                         raw_frag == "npc" || raw_frag == "potato" || raw_frag == "medic" ||
                         raw_frag == "gremlin" || raw_frag == "goblin" || raw_frag == "fox" ||
                         raw_frag == "cat" || raw_frag == "ghost" || raw_frag == "tank" ||
                         raw_frag == "rat" || raw_frag == "beast" || raw_frag == "goat");
                    const uint64_t sub = rng() % (noun_like ? 3 : 2);
                    if (sub == 0) cand = first + " " + raw_frag;
                    else if (sub == 1) cand = handle + " " + raw_frag;
                    else cand = std::string(pick_arr(kTitlePrefixes, rng)) + raw_frag;
                    break;
                }
                case 2: {
                    // Lowercase dot / dash: "ttv.kuro", "lurk.exe", "ghost-42", "noob.pl"
                    const uint64_t sub = rng() % 4;
                    if (sub == 0) cand = raw_frag + "." + handle;
                    else if (sub == 1) cand = handle + "." + raw_frag;
                    else if (sub == 2) cand = raw_frag + pick_arr(kTechExts, rng);
                    else cand = raw_frag + "-" + yr.substr(yr.size() >= 2 ? yr.size() - 2 : 0);
                    break;
                }
                case 3: {
                    // Regional / birth-year real player: "markus.camp", "noob.pl", "tank99", "rage DE"
                    const uint64_t sub = rng() % 3;
                    if (sub == 0) cand = raw_frag + pick_arr(kRegionSuffixes, rng);
                    else if (sub == 1) cand = raw_frag + yr;
                    else cand = first + yr.substr(yr.size() >= 2 ? yr.size() - 2 : 0) + " " + raw_frag;
                    break;
                }
                case 4: {
                    // Classic 2011 gamer prefix: "iTzRush", "oGSnip", "ImAFK", "vGhostz"
                    const std::string pref = pick_arr(kGamerPrefixes, rng);
                    cand = pref + disp + (pref == "v" ? "z" : num);
                    break;
                }
                case 5: {
                    // ALL CAPS punchy tag: "BLITZ99", "GHOST", "BREACH DE"
                    const std::string up = ascii_upper(raw_frag);
                    cand = (rng() % 2 == 0) ? (up + yr.substr(yr.size() >= 2 ? yr.size() - 2 : 0))
                                            : (up + " " + pick_clan_tag(rng, t4_mode));
                    break;
                }
                case 6: {
                    // Clan tag + frag: "[DE] sniper", "[EU] rush", "[PL] tank99"
                    const std::string tag = pick_clan_tag(rng, t4_mode);
                    cand = "[" + tag + "] " + ((rng() % 2 == 0) ? raw_frag : disp) + ((rng() % 3 == 0) ? num : "");
                    break;
                }
                default: {
                    // Clean two-word non-food combo with varied separator (rare underscore)
                    const std::string adj = maybe_leet(pick_arr(kDryAdjectives, rng), rng, 5);
                    const std::string noun = maybe_leet(pick_arr(kDryNouns, rng), rng, 5);
                    static constexpr const char* kSeps[] = {" ", " ", "", ".", "-", "_"};
                    const std::string sep = kSeps[static_cast<size_t>(rng() % 6)];
                    cand = (rng() % 2 == 0) ? (disp + sep + noun + num) : (adj + sep + disp + num);
                    break;
                }
            }
        }

        if (cand.size() > kMaxIw5NameLen && !num.empty() && cand.size() > num.size() &&
            cand.compare(cand.size() - num.size(), num.size(), num) == 0) {
            cand.erase(cand.size() - num.size());
        }
        if (!is_valid_bot_name(cand)) continue;
        if (classify_name_family(cand) != fam_idx) continue;
        return cand;
    }
    return {};
}

// Generates a neutral (non-archetype-telegraphed) handle across 9 distinct lobby styles.
inline std::string make_neutral_candidate(std::mt19937_64& rng, bool t4_mode = false) {
    for (int attempt = 0; attempt < 48; ++attempt) {
        const uint64_t roll = rng() % 100;
        std::string cand;

        if (roll < 14) {
            // Style 0 (14%): Minimalist lowercase handle ("kuro", "vex.", "m0th7", "sable99")
            std::string h = maybe_leet(pick_arr(kShortHandles, rng), rng, 4);
            const uint64_t fmt = rng() % 5;
            if (fmt == 0) cand = h;
            else if (fmt == 1) cand = h + ".";
            else if (fmt == 2) cand = h + pick_arr(kShortNums, rng);
            else if (fmt == 3 && !h.empty()) cand = h + h.back();  // "kuroo", "dusk" -> "duskk"
            else cand = h + "." + std::string(1, static_cast<char>('a' + (rng() % 26)));
        } else if (roll < 28) {
            // Style 1 (14%): Clan tag + handle ("[DE] markus", "[EU] kuro", "[BROS] Mitch", "[H2O2] vex")
            const std::string tag = pick_clan_tag(rng, t4_mode);
            const uint64_t sub = rng() % 5;
            std::string body;
            if (sub == 0) body = pick_arr(kShortHandles, rng);
            else if (sub == 1) body = pick_arr(kFirstNames, rng);
            else if (sub == 2) body = capitalize_word(pick_arr(kFirstNames, rng));
            else if (sub == 3) body = pick_arr(kDryNouns, rng);
            else body = ascii_lower(pick_arr(kChemWords, rng));
            const std::string sep = (rng() % 4 == 0) ? "" : " ";
            const std::string suf = (rng() % 4 == 0) ? pick_arr(kShortNums, rng) : "";
            cand = "[" + tag + "]" + sep + body + suf;
        } else if (roll < 42) {
            // Style 2 (14%): Spaced deadpan phrase or title combo ("just a guy", "elo no trix", "mr anvil")
            if (rng() % 3 != 0) {
                cand = pick_arr(kNeutralSpaced, rng);
            } else {
                const uint64_t sub = rng() % 3;
                if (sub == 0) {
                    cand = std::string(pick_arr(kTitlePrefixes, rng)) + ascii_lower(pick_arr(kDryNouns, rng));
                } else if (sub == 1) {
                    cand = std::string(pick_arr(kTitlePrefixes, rng)) + pick_arr(kFirstNames, rng);
                } else {
                    cand = ascii_lower(pick_arr(kDryAdjectives, rng)) + " " + ascii_lower(pick_arr(kDryNouns, rng));
                }
            }
        } else if (roll < 55) {
            // Style 3 (13%): Ordinary first name + year/initial/region ("markus89", "tobi1997", "lukas.de")
            const std::string first = pick_arr(kFirstNames, rng);
            const std::string cap = capitalize_word(first);
            const std::string yr = pick_arr(kYears, rng);
            const uint64_t sub = rng() % 6;
            if (sub == 0) cand = first + yr;
            else if (sub == 1) cand = cap + yr;
            else if (sub == 2) cand = first + pick_arr(kRegionSuffixes, rng);
            else if (sub == 3) cand = first + "." + std::string(1, static_cast<char>('a' + (rng() % 26)));
            else if (sub == 4) cand = first + " " + yr.substr(yr.size() >= 2 ? yr.size() - 2 : 0);
            else cand = first + "-" + yr.substr(yr.size() >= 2 ? yr.size() - 2 : 0);
        } else if (roll < 67) {
            // Style 4 (12%): Chemistry / odd molecules / formulas / tars ("ketone", "Aldehyde", "coal tar", "[H2O2] kuro")
            const uint64_t sub = rng() % 7;
            const std::string chem = pick_arr(kChemWords, rng);
            if (sub == 0) {
                cand = chem;
            } else if (sub == 1) {
                cand = ascii_lower(chem);
                if (rng() % 3 == 0 && cand.size() + 1 <= kMaxIw5NameLen) cand += ".";
            } else if (sub == 2) {
                cand = ascii_upper(chem);
            } else if (sub == 3) {
                cand = pick_arr(kChemSpaced, rng);
            } else if (sub == 4) {
                const std::string f = pick_arr(kChemFormulas, rng);
                cand = (rng() % 2 == 0) ? f : (f + " " + pick_arr(kShortHandles, rng));
            } else if (sub == 5) {
                cand = "[" + std::string(pick_arr(kChemTags, rng)) + "] " +
                       ((rng() % 2 == 0) ? std::string(pick_arr(kShortHandles, rng)) : ascii_lower(chem));
            } else {
                const std::string base = (rng() % 2 == 0) ? ascii_lower(chem) : chem;
                const uint64_t tail = rng() % 3;
                if (tail == 0) cand = base + pick_arr(kShortNums, rng);
                else if (tail == 1) cand = base + pick_arr(kTechExts, rng);
                else cand = base + "-" + pick_arr(kYears, rng);
            }
        } else if (roll < 77) {
            // Style 5 (10%): Desk / hardware / car / .exe tech tags ("HP LaserJet", "aim.exe", "voss-42")
            if (rng() % 2 == 0) {
                cand = pick_arr(kDeskObjects, rng);
            } else {
                const uint64_t sub = rng() % 4;
                if (sub == 0) cand = std::string(pick_arr(kTechRoots, rng)) + pick_arr(kTechExts, rng);
                else if (sub == 1) cand = std::string(pick_arr(kShortHandles, rng)) + "-" + pick_arr(kYears, rng);
                else if (sub == 2) cand = "404 " + std::string(pick_arr(kTechRoots, rng));
                else cand = "sys." + std::string(pick_arr(kShortHandles, rng));
            }
        } else if (roll < 86) {
            // Style 6 (9%): EU / German / Polish / Slavic flavor ("Bierbauch", "Kowalski", "BobrPL")
            cand = pick_arr(kRegionalClean, rng);
            if (rng() % 4 == 0 && cand.size() + 2 <= kMaxIw5NameLen) {
                const std::string yr = pick_arr(kYears, rng);
                if (yr.size() == 2 && !std::isdigit(static_cast<unsigned char>(cand.back()))) {
                    cand += yr;
                }
            }
        } else if (roll < 93) {
            // Style 7 (7%): ALL CAPS punchy tags & classic 2010 gamer wrappers ("KOWALSKI", "iTzKuro", "---KAI---")
            const uint64_t sub = rng() % 4;
            if (sub == 0) {
                cand = pick_arr(kCapsWords, rng);
                if (rng() % 3 == 0 && cand.size() + 2 <= kMaxIw5NameLen) {
                    const std::string yr = pick_arr(kYears, rng);
                    if (yr.size() == 2) cand += yr;
                }
            } else if (sub == 1) {
                const std::string pref = pick_arr(kGamerPrefixes, rng);
                const std::string core = capitalize_word(pick_arr(kShortHandles, rng));
                cand = pref + core + (pref == "v" ? "z" : pick_arr(kShortNums, rng));
            } else if (sub == 2) {
                const std::string h = ascii_upper(pick_arr(kShortHandles, rng));
                cand = "---" + h + "---";
            } else {
                cand = std::string(pick_arr(kCapsWords, rng)) + " " + pick_clan_tag(rng, t4_mode);
            }
        } else {
            // Style 8 (7%): Dry non-food two-word combo with varied separators (space/none/dot/dash/rare _)
            const std::string adj = maybe_leet(pick_arr(kDryAdjectives, rng), rng, 5);
            const std::string noun = maybe_leet(pick_arr(kDryNouns, rng), rng, 5);
            const std::string suf = pick_arr(kShortNums, rng);
            static constexpr const char* kSeps[] = {" ", " ", "", "", ".", "-", "_"};
            const std::string sep = kSeps[static_cast<size_t>(rng() % 7)];
            cand = adj + sep + noun + suf;
            if (cand.size() > kMaxIw5NameLen && !suf.empty()) {
                cand.erase(cand.size() - suf.size());
            }
        }

        if (!is_valid_bot_name(cand)) continue;
        if (classify_name_family(cand) != -1) continue;
        return cand;
    }
    return {};
}

}  // namespace namegen_detail

// Conservative analytical lower bound on distinct generator pool size across all styles & buckets.
inline double estimated_generator_pool_size() {
    // 75 lean frags * 8 multi-word styles (~60k) + neutral styles (first*yr/region ~5k,
    // clan*handle ~12k, spaced/desk/regional/caps/tech ~3k, dry pairs ~20k) -> >50,000 unique valid names.
    return 50000.0;
}

// Analytical expected overlap between two independent k-bot sessions given owner mix-in share.
inline double expected_pair_overlap(int k, int owner_pool_size, int owner_share_pct) {
    const int pct = std::clamp(owner_share_pct, 0, 100);
    const double k_own = (owner_pool_size > 0) ? (k * (pct / 100.0)) : 0.0;
    const double k_gen = k - k_own;
    const double e_gen = (k_gen * k_gen) / estimated_generator_pool_size();
    const double e_own = (owner_pool_size > 0) ? ((k_own * k_own) / static_cast<double>(owner_pool_size)) : 0.0;
    return e_gen + e_own;
}

struct GeneratedRoster {
    std::vector<std::string> names;
    int owner_mixed_count = 0;
    int generated_count = 0;
    int distinct_families_first12 = 0;
    int max_family_repeat_first12 = 0;
    int neutral_first12 = 0;
};

inline uint64_t make_session_seed(const std::string& nonce) {
    std::random_device rd;
    uint64_t s = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    s ^= static_cast<uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
#ifdef _WIN32
    s ^= static_cast<uint64_t>(::_getpid()) * 0x9e3779b97f4a7c15ULL;
#endif
    for (unsigned char c : nonce) {
        s = (s * 1315423911ULL) ^ c;
    }
    return s;
}

inline bool is_t4_unc_excluded_family(int fam_idx) {
    if (fam_idx < 0 || fam_idx >= kLeanFamilyCount) return false;
    const std::string nm(kLeanFamilyNames[fam_idx]);
    return nm == "femboy" || nm == "streamer" || nm == "sweat" ||
           nm == "quickscoper" || nm == "gremlin" || nm == "rambo";
}

// Generate `count` unique, natural-feeling bot names interleaved in 12-slot blocks:
// each 12-bot lobby gets 7 neutral (~58%) + 5 distinct lean-family (~42%) slots,
// cycling smoothly across the non-femboy _bot_personality.gsc lean families over the full roster.
// `femboy_chance_pct` mirrors bots_personality_femboy (0..100, or < 0 for default 10%):
//   - Rolls a single match-level coin ONCE per roster/lobby/shuffle with probability fpct%.
//   - Always excludes femboy_fam from the normal lean_deck so a lobby NEVER gets >= 2 femboy names.
//   - When the coin lands true, injects EXACTLY ONE femboy_fam slot at a random position inside
//     [0, min(12, count, femboy_window) - 1] (so 6-bot, 8-bot, and 17-bot lobbies all receive it).
//   - When the coin lands false, suppresses all femboy names (including owner "nasenbluten").
inline GeneratedRoster generate_session_roster(
    size_t count,
    const std::vector<std::string>& owner_names,
    int owner_share_pct,
    uint64_t seed,
    int femboy_chance_pct = -1,
    size_t femboy_window = 0,
    bool t4_mode = false,
    bool unc_lobby = false) {
    GeneratedRoster out;
    std::mt19937_64 rng(seed);
    const int pct = std::clamp(owner_share_pct, 0, 100);
    const int total_buckets = kLeanFamilyCount + 1;  // 19 lean families + 1 neutral = 20
    const int femboy_fam = find_lean_family_idx("femboy");
    const int fpct = unc_lobby ? 0 : ((femboy_chance_pct < 0) ? 10 : std::clamp(femboy_chance_pct, 0, 100));
    const bool allow_femboy = !unc_lobby && (femboy_fam >= 0) && (fpct > 0) &&
                              (static_cast<int>(rng() % 100ULL) < fpct);

    // Partition owner names by lean family and shuffle each bucket
    std::vector<std::vector<std::string>> owner_by_bucket(total_buckets);
    for (const auto& nm : owner_names) {
        if (!is_valid_bot_name(nm)) continue;
        const int fam = classify_name_family(nm);
        if (!allow_femboy && fam == femboy_fam) continue;
        if (unc_lobby && is_t4_unc_excluded_family(fam)) continue;
        const int b = (fam >= 0 && fam < kLeanFamilyCount) ? fam : kLeanFamilyCount;
        owner_by_bucket[b].push_back(nm);
    }
    for (auto& vec : owner_by_bucket) {
        std::shuffle(vec.begin(), vec.end(), rng);
    }

    // Build a deck of shuffled non-femboy lean family permutations so families cycle cleanly
    // without repeats and normal lean slots NEVER draw femboy_fam.
    std::vector<int> lean_deck;
    size_t lean_pos = 0;
    auto next_lean_family = [&](int skip_fam = -1) -> int {
        for (int guard = 0; guard < kLeanFamilyCount + 4; ++guard) {
            if (lean_pos >= lean_deck.size()) {
                lean_deck.clear();
                lean_deck.reserve(kLeanFamilyCount);
                for (int f = 0; f < kLeanFamilyCount; ++f) {
                    if (f == femboy_fam) continue;
                    if (unc_lobby && is_t4_unc_excluded_family(f)) continue;
                    lean_deck.push_back(f);
                }
                std::shuffle(lean_deck.begin(), lean_deck.end(), rng);
                lean_pos = 0;
            }
            const int f = lean_deck[lean_pos++];
            if (f != skip_fam) return f;
        }
        return 0;
    };

    // Each 12-slot block has 5 distinct lean families + 7 neutral slots, shuffled within the block.
    // When allow_femboy is true, inject EXACTLY ONE femboy_fam slot inside the first lobby window
    // [0, min(12, count, femboy_window) - 1] so small (6-bot/8-bot) and full lobbies both get it.
    const size_t raw_win = (femboy_window > 0) ? femboy_window : count;
    const size_t first_win = std::min<size_t>(12, std::min<size_t>(count, raw_win));
    std::vector<int> bucket_order;
    bucket_order.reserve(count + 24);
    bool first_block = true;
    while (bucket_order.size() < count + 24) {
        std::vector<int> block;
        block.reserve(12);
        if (first_block && allow_femboy && first_win > 0) {
            block.push_back(femboy_fam);
            for (int k = 0; k < 4; ++k) block.push_back(next_lean_family(femboy_fam));
        } else {
            for (int k = 0; k < 5; ++k) block.push_back(next_lean_family());
        }
        for (int n = 0; n < 7; ++n) block.push_back(kLeanFamilyCount);
        std::shuffle(block.begin(), block.end(), rng);
        if (first_block && allow_femboy && first_win > 0 && first_win < block.size()) {
            size_t fpos = block.size();
            for (size_t i = 0; i < block.size(); ++i) {
                if (block[i] == femboy_fam) {
                    fpos = i;
                    break;
                }
            }
            if (fpos < block.size() && fpos >= first_win) {
                const size_t dst = static_cast<size_t>(rng() % first_win);
                std::swap(block[fpos], block[dst]);
            }
        }
        first_block = false;
        for (int b : block) bucket_order.push_back(b);
    }

    std::set<std::string> used_lower;
    bool femboy_emitted = false;
    size_t idx = 0;
    while (out.names.size() < count && idx < bucket_order.size() * 4) {
        int bucket = bucket_order[idx % bucket_order.size()];
        ++idx;
        if (bucket == femboy_fam && (!allow_femboy || femboy_emitted)) {
            bucket = kLeanFamilyCount;
        }

        std::string pick;
        bool from_owner = false;
        const bool want_owner = (pct > 0) && (static_cast<int>(rng() % 100) < pct);
        if (want_owner && !owner_by_bucket[bucket].empty()) {
            while (!owner_by_bucket[bucket].empty()) {
                std::string cand = owner_by_bucket[bucket].back();
                owner_by_bucket[bucket].pop_back();
                if (used_lower.find(dedup_name_key(cand, t4_mode)) == used_lower.end()) {
                    pick = std::move(cand);
                    from_owner = true;
                    break;
                }
            }
        }

        if (pick.empty()) {
            for (int tries = 0; tries < 24; ++tries) {
                std::string cand = (bucket < kLeanFamilyCount)
                                   ? namegen_detail::make_lean_candidate(bucket, rng, t4_mode)
                                   : namegen_detail::make_neutral_candidate(rng, t4_mode);
                if (!cand.empty() && used_lower.find(dedup_name_key(cand, t4_mode)) == used_lower.end()) {
                    pick = std::move(cand);
                    break;
                }
            }
        }

        if (!pick.empty()) {
            if (bucket == femboy_fam || is_femboy_name(pick)) {
                femboy_emitted = true;
            }
            used_lower.insert(dedup_name_key(pick, t4_mode));
            out.names.push_back(std::move(pick));
            if (from_owner) ++out.owner_mixed_count;
            else ++out.generated_count;
        }
    }

    // Measure first-12 lean spread and neutral balance
    std::map<int, int> fam_counts;
    const size_t first_n = std::min<size_t>(12, out.names.size());
    for (size_t i = 0; i < first_n; ++i) {
        const int f = classify_name_family(out.names[i]);
        if (f >= 0) {
            ++fam_counts[f];
        } else {
            ++out.neutral_first12;
        }
    }
    out.distinct_families_first12 = static_cast<int>(fam_counts.size());
    for (const auto& [_, c] : fam_counts) {
        if (c > out.max_family_repeat_first12) out.max_family_repeat_first12 = c;
    }
    return out;
}

inline std::string render_bots_txt(const std::vector<std::string>& names) {
    std::ostringstream ss;
    for (const auto& n : names) ss << n << "\n";
    return ss.str();
}

}  // namespace bwded
