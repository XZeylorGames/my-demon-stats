// My Demon Stats par XZeylor Games
// Aucun bouton ajoute au profil  : sur son propre profil,
// cliquer l'icone/compteur demons ouvre la page My Demon Stats.
// Page de classement des demons completes :
//   1. Niveaux Integrated Demonlist (IDL) d'abord, par placement.
//      Integrated Demonlist affiche les placements AREDL (All Rated
//      Extreme Demons List) : uniquement des demons rated, donc
//      aucun niveau unrated dans le classement.
//   2. Autres demons ensuite, par tier GDDL (gdladder.com) decroissant.
// Usual Skill (haut a droite) = somme des ratings des 5 premiers / 5,
// TOUJOURS divisee par 5 . Chargement progressif par difficulte GD
// decroissante  : Extreme Demons d'abord (les
// plus difficiles en premier), puis Insane, Hard, Medium et Easy en
// dernier. Chaque vague s'affiche des qu'elle est detectee, placee dans
// le classement final, avant que la difficulte inferieure apparaisse.
// Recherches GDDL tiers les plus hauts d'abord  : submissions demandees triees cote serveur par rating
// decroissant (sort=levelRating&sortDirection=desc, verifie en direct),
// premiere page affichee avant les suivantes, et file de recuperation
// des tiers/noms manquants priorisee par tier estime decroissant.
// Rythme VISIBLE etape par etape  : les vagues existaient deja, mais sans aucune pause entre
// elles ; avec le cache de session et les requetes paralleles, Hard,
// Medium et Easy se publiaient en quelques millisecondes, donc l'UI
// les voyait d'un coup. Maintenant chaque etape (difficulte, decoupee
// en groupes de 12 demons, tiers hauts d'abord) reste affichee au
// moins 200 ms avant que la suivante apparaisse, cache ou pas .
//
// Sources de donnees (verifiees le 2026-12-30, acces public sans cle) :
// - Integrated Demonlist / AREDL : https://api.aredl.net
//     /v2/api/aredl/levels                   -> tableau JSON : level_id,
//         position, name, status (MainList/Legacy, Legacy ignore),
//         gddl_tier. C'est l'endpoint exact que charge le mod
//         Integrated Demonlist (verifie dans son code source et en
//         direct le 2026-12-30 : 1683 niveaux MainList, tous rated).
// - GDDL : https://gdladder.com/api
//     /user?name=<nom>                       -> id du joueur GDDL
//     /user/<id>/submissions?page=&limit=25&sort=levelRating
//         &sortDirection=desc                -> submissions, tiers hauts d'abord
//     /levels/<ingame_id>                    -> tier d'un niveau
// Correction Unrated  : cause trouvee dans le code . Chaque tier etait
// cherche UNE seule fois (enrichAttempted + plafond 200), en lots
// paralleles de 8, alors que l'API GDDL limite a 100 requetes/minute
// (doc officielle) : les requetes en trop echouent (429/reseau),
// tierSearched restait false, et a la fin du chargement l'UI
// basculait le spinner en "Unrated" (showSpinner exigeait loading).
// Un echec reseau etait donc affiche comme une absence de tier.
// Correction : reponse HTTP distinguee (200/404 = reponse definitive,
// 429/5xx/reseau = reessayer avec attente), balayage final de tous
// les tiers encore inconnus, reessais en arriere-plan apres la fin,
// et spinner tant que l'absence n'est pas prouvee. "Unrated"
// seulement apres reponse definitive d'absence (404, ou niveau GDDL
// connu avec rating nul).
// Vitesse  : le correctif Unrated  avait ralenti
// l'affichage (lots de 4, reessais bloquants avant l'etape suivante,
// balayage final avant la fin, aucun cache entre sessions). Sans
// reintroduire le bug : cache PERSISTANT sur l'appareil (tiers, noms,
// placements, absences prouvees, comptes), pool de 12 workers
// priorises tiers hauts d'abord avec fenetre glissante GDDL
// (90 requetes/minute, sous la limite de 100), les etapes
// s'affichent sans attendre la fin des tiers (spinner par ligne),
// donnees en ligne en parallele des vagues locales, rythme d'etapes
// raccourci, et fin de chargement declaree des la liste complete
// (les tiers encore en echec se resolvent en arriere-plan, spinner,
// jamais Unrated a tort).
// Demons officiels inclus : Clubstep (id 1, tier GDDL 3), Theory of
// Everything 2 (id 2, tier 3), Deadlocked (id 3, tier 5), classes par
// tier GDDL comme les autres demons hors Integrated Demonlist, quand ils
// figurent dans les submissions GDDL du joueur.
// Le serveur GD ne donne que le NOMBRE de demons d'un autre joueur,
// jamais la liste : les completions viennent donc des donnees locales
// du joueur et de GDDL (submissions a 100%) ; l'Integrated Demonlist
// (AREDL) ne fournit que les placements des extremes rated.
// Aucun niveau unrated (0 stars) n'apparait : ni dans la liste, ni
// dans le compteur, ni dans l'Usual Skill, ni comme Hardest, ni en
// provisoire. Un placement IDL prouve un demon rated (10 stars).

#include <Geode/Geode.hpp>
#include <Geode/modify/ProfilePage.hpp>
#include <Geode/modify/DemonInfoPopup.hpp>
#include <Geode/modify/FLAlertLayer.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/binding/GJAccountManager.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/LevelInfoLayer.hpp>
#include <Geode/binding/LevelSelectLayer.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/LoadingSpinner.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/cocos.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <filesystem>
#include <cmath>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace geode::prelude;

void ensureRankFetch(); // defini plus bas, apres collectLocalDemons

namespace {

// ------------------------------------------------------------------ data ----
struct DemonEntry {
    int levelId = 0;          // id GD du niveau (0 si inconnu)
    std::string name;
    int placement = 0;        // placement Integrated Demonlist (0 = absent)
    double rating = 0.0;      // rating GDDL precis (0 = inconnu)
    bool tierSearched = false; // recherche GDDL du tier terminee
    int stars = -1;           // etoiles GD : -1 inconnu, 0 = non rated
                              // (0 stars : niveau EXCLU du classement,
                              // demande de Romi), >0 = rated
    int difficultyRank = 0;   // 5 Extreme, 4 Insane, 3 Hard, 2 Medium,
                              // 1 Easy, 0 difficulte inconnue
    int tier() const {
        return rating > 0 ? static_cast<int>(std::lround(rating)) : 0;
    }
};

struct FetchResult {
    std::vector<DemonEntry> demons;
    std::string note;         // message d'etat / limites rencontrees
    bool gddlFound = false;
    bool demonlistFound = false;
};

std::string urlEncode(std::string const& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower((unsigned char)c));
    return s;
}

// Les polices bitmap GD ne couvrent que l'ASCII imprimable : tout autre
// caractere (accents, symboles, octets UTF-8) s'affiche en point
// d'interrogation ou en glyphe manquant. On nettoie donc tout texte
// affiche (noms de niveaux, pseudo, statut) avant de le donner a un label.
std::string sanitizeForFont(std::string const& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 32 && c < 127) out += static_cast<char>(c);
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
}

// Cache de session : placements Demonlist et ratings GDDL deja recuperes
// sont reutilises a la reouverture de la page (chargement quasi instantane
// la 2e fois). Protege par mutex car les requetes partent en parallele.
std::mutex g_cacheMutex;
std::unordered_map<int, DemonEntry> g_listInfoCache; // ingame_id -> placement/nom
std::unordered_map<int, double> g_ratingCache;       // ingame_id -> rating
std::unordered_map<int, std::string> g_nameCache;    // ingame_id -> nom
std::unordered_map<int, int> g_difficultyCache;      // ingame_id -> rang
bool g_demonlistListLoaded = false; // liste Demonlist deja recuperee (cache mutex)
std::map<int, bool> g_tierAbsentCache; // ingame_id -> absence de tier PROUVEE
                                       // (404 ou rating nul, )

// ---- Cache persistant + limite GDDL  ----
// Le cache de session repartait de zero a chaque lancement du jeu :
// ~86 recherches de tiers individuelles a refaire, en heurtant la
// limite GDDL de 100 requetes/minute. On persiste donc tiers, noms,
// difficultes, absences prouvees, placements Demonlist et ids de
// comptes dans le dossier de sauvegarde du mod. Visite suivante :
// presque aucune requete, affichage quasi immediat. Les placements
// Demonlist sont rafraichis apres 6 h, les comptes apres 24 h ; les
// tiers/noms restent (ils bougent lentement) et tout tier encore
// inconnu continue d'etre cherche, spinner, jamais Unrated a tort.
std::mutex g_persistentMutex;
bool g_persistentLoaded = false;
long long g_cacheSavedAt = 0;
long long g_demonlistCachedAt = 0;
long long g_accountsCachedAt = 0;
std::string g_cachedUsername;
int g_cachedGddlUserId = -1;
int g_cachedDemonlistUserId = -1;
std::chrono::steady_clock::time_point g_lastCacheSave{};
void loadPersistentCache();
void savePersistentCache(bool force = false);

// Fenetre glissante GDDL : au plus 90 requetes/minute (marge sous la
// limite officielle de 100), priorite aux tiers hauts via l'ordre de
// la file. On peut donc paralleliser fort sans declencher de 429.
std::mutex g_gddlRateMutex;
std::deque<std::chrono::steady_clock::time_point> g_gddlRequestTimes;
void acquireGddlSlot() {
    while (true) {
        std::chrono::milliseconds wait{0};
        {
            std::lock_guard<std::mutex> lock(g_gddlRateMutex);
            auto now = std::chrono::steady_clock::now();
            while (!g_gddlRequestTimes.empty()
                   && now - g_gddlRequestTimes.front()
                       > std::chrono::seconds(60)) {
                g_gddlRequestTimes.pop_front();
            }
            if (g_gddlRequestTimes.size() < 90) {
                g_gddlRequestTimes.push_back(now);
                return;
            }
            wait = std::chrono::duration_cast<std::chrono::milliseconds>(
                g_gddlRequestTimes.front() + std::chrono::seconds(60)
                - now) + std::chrono::milliseconds(50);
        }
        std::this_thread::sleep_for(wait);
    }
}

// ---- Classement partage + prechargement progressif  ----
// Precision de le prechargement ne doit JAMAIS bloquer ni
// retarder l'ouverture du jeu. Le jeu s'ouvre normalement, puis en
// arriere-plan, progressivement (etape par etape, plus difficiles
// d'abord), les demons completes se chargent dans My Demon Stats
// meme si on n'a pas encore visite la page. Quand on visite
// ensuite, tout ou une grande partie est deja charge : la page
// affiche immediatement la partie deja prechargee et le reste
// continue d'arriver progressivement, sans relancer un chargement
// depuis zero. Etat ci-dessous : thread principal seulement
// (les publications du thread de chargement y sont requeuees).
std::vector<DemonEntry> g_latestRanking; // dernier classement publie
bool g_rankingDone = false;
bool g_rankFetchRunning = false;
std::map<int, int> g_rankCache; // levelId (officiels 1/2/3) -> rang final
using RankingListener =
    std::function<void(std::vector<DemonEntry> const&, bool)>;
struct RankingListenerEntry { int id; RankingListener callback; };
std::vector<RankingListenerEntry> g_rankingListeners;
int g_nextRankingListenerId = 1;

// Clic sur le rang  : le rang a cote du nom
// sur la page d'un niveau devient cliquable. Clic = ouvrir My Demon
// Stats, defiler jusqu'a l'endroit du niveau dans le classement et
// faire clignoter sa ligne : vert si complete, rouge si non complete.
// Un demon non complete n'est insere que PROVISOIREMENT, uniquement
// dans cette visite via le clic sur le rang : il ne rentre jamais
// dans g_latestRanking, ni dans le compteur, l'Usual Skill ou le
// Hardest, et il a disparu a la visite normale suivante (prevention
// des bugs demandee par aucune persistance du provisoire).
struct HighlightTarget {
    bool active = false;
    int levelId = 0;
    bool completed = true;
    bool hasProvisional = false;
    DemonEntry provisional; // seulement si non complete
};
struct RankTapInfo {
    bool known = false;     // rang connu : clic autorise
    bool completed = true;
    DemonEntry entry;       // entree reelle ou candidat hypothetique
};
std::map<int, RankTapInfo> g_rankTapInfo; // levelId -> info clic rang
int addRankingListener(RankingListener callback) {
    int id = g_nextRankingListenerId++;
    g_rankingListeners.push_back({id, std::move(callback)});
    return id;
}
void removeRankingListener(int id) {
    g_rankingListeners.erase(
        std::remove_if(g_rankingListeners.begin(),
                       g_rankingListeners.end(),
                       [id](RankingListenerEntry const& e) {
                           return e.id == id;
                       }),
        g_rankingListeners.end());
}

// Valeurs GD de m_demonDifficulty / cle serveur 43 (verifiees) :
// 3 = Easy, 4 = Medium, 0 = Hard, 5 = Insane, 6 = Extreme.
int difficultyRankFromGDValue(int value) {
    switch (value) {
        case 6: return 5;
        case 5: return 4;
        case 0: return 3;
        case 4: return 2;
        case 3: return 1;
        default: return 0;
    }
}

// Difficulte texte GDDL (Meta.difficulty, verifiee en direct) :
// "easy" / "medium" / "hard" / "insane" / "extreme".
int difficultyRankFromString(std::string value) {
    value = lower(value);
    if (value == "extreme") return 5;
    if (value == "insane") return 4;
    if (value == "hard") return 3;
    if (value == "medium") return 2;
    if (value == "easy") return 1;
    return 0;
}

char const* difficultyRankName(int rank) {
    switch (rank) {
        case 5: return "Extreme";
        case 4: return "Insane";
        case 3: return "Hard";
        case 2: return "Medium";
        case 1: return "Easy";
        default: return "Unknown";
    }
}

// Tier estime pour PRIORISER les recherches GDDL  : les tiers
// les plus hauts sont recherches avant les plus bas. Rating connu si on
// l'a ; sinon borne haute de la fourchette GDDL de la difficulte
// (Easy 1-5, Medium 6-10, Hard 11-15, Insane 16-20, Extreme 21-39),
// pour qu'un demon potentiellement tres haut passe avant un tier bas
// deja connu. Difficulte inconnue : optimiste (39), elle est de toute
// facon la derniere vague.
double priorityTier(DemonEntry const& e) {
    if (e.rating > 0) return e.rating;
    switch (std::clamp(e.difficultyRank, 0, 5)) {
        case 5: return 39.0;
        case 4: return 20.0;
        case 3: return 15.0;
        case 2: return 10.0;
        case 1: return 5.0;
        default: return 39.0;
    }
}

// Rythme d'affichage etape par etape  : une etape = au plus
// 12 demons d'une meme difficulte, tiers les plus hauts d'abord, et au
// moins 200 ms entre deux etapes, meme quand tout vient du cache.
// Le temps de reseau d'une etape compte dans ces 200 ms : si les tiers
// mettent plus longtemps a arriver, aucune pause supplementaire.
constexpr size_t kRevealChunkSize = 16;
constexpr int kRevealStepMs = 200;

// Ordre d'apparition a l'interieur d'une etape : placement Demonlist
// d'abord, puis rating connu (ou en cache de session) decroissant,
// puis tier estime decroissant. Les tiers GDDL les plus hauts
// apparaissent donc avant les plus bas, comme demande par the player.
double knownRating(DemonEntry const& e) {
    if (e.rating > 0) return e.rating;
    if (e.levelId > 0) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        auto it = g_ratingCache.find(e.levelId);
        if (it != g_ratingCache.end()) return it->second;
    }
    return 0.0;
}

void sortRevealCandidates(std::vector<DemonEntry>& demons) {
    std::sort(demons.begin(), demons.end(),
              [](DemonEntry const& a, DemonEntry const& b) {
                  bool aList = a.placement > 0, bList = b.placement > 0;
                  if (aList != bList) return aList;
                  if (aList) return a.placement < b.placement;
                  double ra = knownRating(a), rb = knownRating(b);
                  if (ra != rb) return ra > rb;
                  double pa = priorityTier(a), pb = priorityTier(b);
                  if (pa != pb) return pa > pb;
                  return a.name < b.name;
              });
}

void sortDemons(std::vector<DemonEntry>& demons) {
    std::sort(demons.begin(), demons.end(),
              [](DemonEntry const& a, DemonEntry const& b) {
                  bool aList = a.placement > 0, bList = b.placement > 0;
                  if (aList != bList) return aList;
                  if (aList) return a.placement < b.placement;
                  if (a.rating != b.rating) return a.rating > b.rating;
                  // A rating egal (souvent inconnu pendant le
                  // chargement) : tier estime le plus haut d'abord.
                  // Un Unrated (rating 0) reste sous tout demon note.
                  double pa = priorityTier(a), pb = priorityTier(b);
                  if (pa != pb) return pa > pb;
                  return a.name < b.name;
              });
}

struct JsonResponse {
    matjson::Value json;
    int status = 0;      // code HTTP (0 = pas de reponse / reseau)
    bool parsed = false; // corps JSON lisible
};

// Reponse HTTP complete  : distinguer une reponse definitive
// (200 = niveau connu, 404 = niveau absent de GDDL) d'un echec a
// reessayer (429 rate limit, 5xx, reseau). Avant, tout echec donnait
// un JSON vide, indistinguable d'une absence de tier.
JsonResponse getJsonEx(std::string const& url) {
    if (url.find("gdladder.com") != std::string::npos) acquireGddlSlot();
    JsonResponse out;
    auto req = web::WebRequest();
    req.header("Accept", "application/json");
    req.header("User-Agent", "MyDemonStats-XZeylorGames/1.0.0");
    auto res = req.getSync(url);
    out.status = res.code();
    auto json = res.json();
    if (json.isOk()) {
        out.json = json.unwrap();
        out.parsed = true;
    }
    return out;
}

matjson::Value getJson(std::string const& url) {
    auto r = getJsonEx(url);
    if (r.status < 200 || r.status >= 300 || !r.parsed) {
        return matjson::Value();
    }
    return r.json;
}

int jInt(matjson::Value const& v, char const* key, int def = 0) {
    if (!v.isObject() || !v.contains(key)) return def;
    return static_cast<int>(v[key].asInt().unwrapOr(def));
}
double jDouble(matjson::Value const& v, char const* key, double def = 0) {
    if (!v.isObject() || !v.contains(key)) return def;
    auto r = v[key].asDouble();
    if (r.isOk()) return r.unwrap();
    auto asInt = v[key].asInt();
    if (asInt.isOk()) return static_cast<double>(asInt.unwrap());
    // Rating parfois serialise en chaine selon l'endpoint  :
    // le lire aussi, sinon il tombait a 0 et affichait Unrated.
    auto asStr = v[key].asString();
    if (asStr.isOk()) {
        try { return std::stod(asStr.unwrap()); } catch (...) {}
    }
    return def;
}

std::string jStr(matjson::Value const& v, char const* key);

// Resultat d'une recherche de tier GDDL .
struct GddlLevelResult {
    bool definitive = false; // reponse prouvee : tier present OU absent
    double rating = 0.0;
    std::string name;
    int difficultyRank = 0;
    int lastStatus = 0;
};

// Cherche le tier d'un niveau sur GDDL avec reessais. L'API GDDL
// limite a 100 requetes/minute (doc officielle) : un 429, un 5xx ou
// un echec reseau n'est JAMAIS une absence de tier, on reessaie avec
// une attente croissante. Seuls un 200 (niveau connu, rating present
// ou nul) et un 404 (niveau absent de GDDL) sont definitifs.
// ignoreAbsent : niveau Integrated Demonlist. Un placement IDL
// prouve un demon rated, donc un tier GDDL existe : une ancienne
// "absence prouvee" en cache ne doit jamais empecher de le chercher
// ni d'afficher le tier a cote du placement (bug signale par Romi).
GddlLevelResult fetchGddlLevel(int levelId, bool ignoreAbsent = false) {
    GddlLevelResult out;
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        auto ri = g_ratingCache.find(levelId);
        if (ri != g_ratingCache.end() && ri->second > 0) {
            out.definitive = true;
            out.rating = ri->second;
            auto ni = g_nameCache.find(levelId);
            if (ni != g_nameCache.end()) out.name = ni->second;
            auto di = g_difficultyCache.find(levelId);
            if (di != g_difficultyCache.end()) {
                out.difficultyRank = di->second;
            }
            return out;
        }
        if (!ignoreAbsent && g_tierAbsentCache.count(levelId)) {
            out.definitive = true; // absence deja prouvee
            return out;
        }
    }
    // Vitesse plus d'attentes bloquantes de plusieurs
    // secondes dans le worker. La fenetre glissante (90/min) evite
    // les 429 ; si un 429 arrive quand meme, on rend la main tout de
    // suite (spinner) et les reessais en arriere-plan reprennent
    // plus tard. Un seul reessai rapide pour reseau/5xx.
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt > 0) {
            if (out.lastStatus == 429) break;
            std::this_thread::sleep_for(
                std::chrono::milliseconds(250));
            // Les submissions ont pu remplir le cache entre-temps :
            // ne pas refaire une requete deja resolue.
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            auto ri = g_ratingCache.find(levelId);
            if (ri != g_ratingCache.end() && ri->second > 0) {
                out.definitive = true;
                out.rating = ri->second;
                return out;
            }
            if (!ignoreAbsent && g_tierAbsentCache.count(levelId)) {
                out.definitive = true;
                return out;
            }
        }
        auto r = getJsonEx("https://gdladder.com/api/levels/"
                           + std::to_string(levelId));
        out.lastStatus = r.status;
        if (r.status == 404) {
            if (ignoreAbsent) {
                // Demonlist = rated : un 404 ne prouve pas l'absence
                // de tier, on reessaiera en arriere-plan (spinner).
                log::warn("My Demon Stats: tier GDDL niveau Demonlist "
                          "{} introuvable (404), reessai plus tard",
                          levelId);
                return out;
            }
            out.definitive = true; // absent de GDDL : Unrated legitime
            {
                std::lock_guard<std::mutex> lock(g_cacheMutex);
                g_tierAbsentCache[levelId] = true;
            }
            savePersistentCache();
            return out;
        }
        if (r.status >= 200 && r.status < 300 && r.parsed
            && r.json.isObject()
            && !(r.json.contains("statusCode")
                 && jInt(r.json, "statusCode") >= 400)) {
            out.definitive = true;
            out.rating = jDouble(r.json, "rating");
            if (r.json.contains("Meta")) {
                out.name = jStr(r.json["Meta"], "name");
                out.difficultyRank = difficultyRankFromString(
                    jStr(r.json["Meta"], "difficulty"));
            }
            {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            if (out.rating > 0) {
                g_ratingCache[levelId] = out.rating;
            } else if (!ignoreAbsent) {
                // Niveau connu de GDDL mais rating nul : pas de tier,
                // absence prouvee, Unrated legitime. Pour un niveau
                // Demonlist on ne conclut pas : tier a re-chercher.
                g_tierAbsentCache[levelId] = true;
            } else {
                out.definitive = false;
            }
            if (!out.name.empty()) g_nameCache[levelId] = out.name;
            if (out.difficultyRank > 0) {
                g_difficultyCache[levelId] = out.difficultyRank;
            }
            }
            savePersistentCache();
            return out;
        }
        // 429 / 5xx / reseau / corps illisible : reessayer, jamais
        // conclure Unrated.
        log::warn("My Demon Stats: tier GDDL niveau {} tentative {} "
                  "echouee (HTTP {}), reessai",
                  levelId, attempt + 1, r.status);
    }
    return out; // definitive=false : spinner, reessai plus tard
}
std::string jStr(matjson::Value const& v, char const* key) {
    if (!v.isObject() || !v.contains(key)) return "";
    return v[key].asString().unwrapOr("");
}

// Placements Integrated Demonlist : le mod Integrated Demonlist
// affiche les placements AREDL (All Rated Extreme Demons List),
// charges depuis cet endpoint public exact (verifie en direct et
// dans le code source du mod le 2026-12-30). Reponse : tableau
// JSON [{level_id, position, name, status, gddl_tier, ...}].
// Les niveaux Legacy sont ignores, comme dans Integrated
// Demonlist. Tous les niveaux MainList sont rated (10 stars) :
// aucun unrated ne peut donc entrer par cette source. Le tier
// affiche reste le rating GDDL decimal, cherche separement et
// montre a cote du placement IDL.
bool fetchIntegratedDemonlist() {
    auto json = getJson("https://api.aredl.net/v2/api/aredl/levels");
    if (!json.isArray()) return false;
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    std::unordered_map<int, DemonEntry> fresh;
    for (auto const& lv : json.asArray().unwrap()) {
        if (jStr(lv, "status") == "Legacy") continue;
        DemonEntry e;
        e.levelId = jInt(lv, "level_id");
        e.placement = jInt(lv, "position");
        e.name = jStr(lv, "name");
        e.stars = 10; // AREDL = demons rated uniquement
        e.difficultyRank = 5;
        if (e.levelId > 0 && e.placement > 0) {
            fresh[e.levelId] = e;
            g_difficultyCache[e.levelId] = 5;
        }
    }
    if (fresh.empty()) return false;
    g_listInfoCache = std::move(fresh);
    g_demonlistListLoaded = true;
    g_demonlistCachedAt = static_cast<long long>(std::time(nullptr));
    log::info("My Demon Stats: Integrated Demonlist charge "
              "({} placements AREDL)", g_listInfoCache.size());
    return true;
}

// ---- Cache persistant : implementation  ----
std::filesystem::path persistentCachePath() {
    return std::filesystem::path(Mod::get()->getSaveDir().string())
        / "tier-cache.json";
}
void loadPersistentCache() {
    std::lock_guard<std::mutex> plock(g_persistentMutex);
    if (g_persistentLoaded) return;
    g_persistentLoaded = true;
    auto res = utils::file::readJson(persistentCachePath().string());
    if (!res) return;
    auto root = res.unwrap();
    if (!root.isObject()) return;
    g_cacheSavedAt = static_cast<long long>(
        root["savedAt"].asInt().unwrapOr(0));
    // Cache v2 : les placements viennent maintenant de l'Integrated
    // Demonlist (AREDL). Un ancien cache (placements Global
    // Demonlist, compte Demonlist) est ignore pour les placements :
    // ils seront recharges depuis l'IDL, jamais melanges.
    bool cacheV2 = static_cast<int>(
        root["cacheVersion"].asInt().unwrapOr(0)) >= 2;
    g_demonlistCachedAt = cacheV2 ? static_cast<long long>(
        root["idlAt"].asInt().unwrapOr(0)) : 0;
    g_accountsCachedAt = static_cast<long long>(
        root["accountsAt"].asInt().unwrapOr(0));
    g_cachedUsername = root["username"].asString().unwrapOr("");
    g_cachedGddlUserId = static_cast<int>(
        root["gddlUserId"].asInt().unwrapOr(-1));
    g_cachedDemonlistUserId = -1; // plus de compte Demonlist
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    auto ratings = root["ratings"];
    if (ratings.isObject()) {
        for (auto const& value : ratings) {
            auto key = value.getKey().value_or("");
            int id = 0;
            try { id = std::stoi(key); } catch (...) { continue; }
            double rating = value.asDouble().unwrapOr(0);
            if (id > 0 && rating > 0 && !g_ratingCache.count(id)) {
                g_ratingCache[id] = rating;
            }
        }
    }
    auto names = root["names"];
    if (names.isObject()) {
        for (auto const& value : names) {
            auto key = value.getKey().value_or("");
            int id = 0;
            try { id = std::stoi(key); } catch (...) { continue; }
            auto name = value.asString().unwrapOr("");
            if (id > 0 && !name.empty() && !g_nameCache.count(id)) {
                g_nameCache[id] = name;
            }
        }
    }
    auto diffs = root["difficulty"];
    if (diffs.isObject()) {
        for (auto const& value : diffs) {
            auto key = value.getKey().value_or("");
            int id = 0;
            try { id = std::stoi(key); } catch (...) { continue; }
            int rank = static_cast<int>(value.asInt().unwrapOr(0));
            if (id > 0 && rank > 0 && !g_difficultyCache.count(id)) {
                g_difficultyCache[id] = rank;
            }
        }
    }
    auto absent = root["absent"];
    if (absent.isArray()) {
        for (auto const& value : absent.asArray().unwrap()) {
            int id = static_cast<int>(value.asInt().unwrapOr(0));
            if (id > 0) g_tierAbsentCache[id] = true;
        }
    }
    auto placements = root["placements"];
    if (cacheV2 && placements.isObject()) {
        for (auto const& value : placements) {
            auto key = value.getKey().value_or("");
            int id = 0;
            try { id = std::stoi(key); } catch (...) { continue; }
            if (id <= 0 || g_listInfoCache.count(id)) continue;
            DemonEntry e;
            e.levelId = id;
            e.placement = static_cast<int>(
                value["placement"].asInt().unwrapOr(0));
            e.name = value["name"].asString().unwrapOr("");
            e.stars = 10; // placement IDL = demon rated
            e.difficultyRank = 5;
            if (e.placement > 0) {
                g_listInfoCache[id] = e;
                g_difficultyCache[id] = 5;
            }
        }
        if (!g_listInfoCache.empty()) g_demonlistListLoaded = true;
    }
    log::info("My Demon Stats: cache persistant charge "
              "({} tiers, {} placements)",
              g_ratingCache.size(), g_listInfoCache.size());
}
void savePersistentCache(bool force) {
    std::lock_guard<std::mutex> plock(g_persistentMutex);
    auto now = std::chrono::steady_clock::now();
    if (!force && g_lastCacheSave.time_since_epoch().count() != 0
        && now - g_lastCacheSave < std::chrono::seconds(3)) {
        return; // ecritures regroupees, pas a chaque tier
    }
    g_lastCacheSave = now;
    auto root = matjson::Value::object();
    long long nowUnix = static_cast<long long>(std::time(nullptr));
    root["savedAt"] = static_cast<int64_t>(nowUnix);
    root["cacheVersion"] = 2;
    root["idlAt"] = static_cast<int64_t>(g_demonlistCachedAt);
    root["accountsAt"] = static_cast<int64_t>(g_accountsCachedAt);
    root["username"] = g_cachedUsername;
    root["gddlUserId"] = g_cachedGddlUserId;
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        auto ratings = matjson::Value::object();
        for (auto const& [id, rating] : g_ratingCache) {
            if (rating > 0) ratings[std::to_string(id)] = rating;
        }
        root["ratings"] = ratings;
        auto names = matjson::Value::object();
        for (auto const& [id, name] : g_nameCache) {
            if (!name.empty()) names[std::to_string(id)] = name;
        }
        root["names"] = names;
        auto diffs = matjson::Value::object();
        for (auto const& [id, rank] : g_difficultyCache) {
            if (rank > 0) diffs[std::to_string(id)] = rank;
        }
        root["difficulty"] = diffs;
        auto absent = matjson::Value::array();
        for (auto const& [id, proven] : g_tierAbsentCache) {
            if (proven) absent.push(id);
        }
        root["absent"] = absent;
        auto placements = matjson::Value::object();
        for (auto const& [id, e] : g_listInfoCache) {
            if (e.placement <= 0) continue;
            auto node = matjson::Value::object();
            node["placement"] = e.placement;
            node["name"] = e.name;
            placements[std::to_string(id)] = node;
        }
        root["placements"] = placements;
    }
    std::error_code ec;
    std::filesystem::create_directories(
        persistentCachePath().parent_path(), ec);
    (void)utils::file::writeStringSafe(
        persistentCachePath().string(), root.dump());
    g_cacheSavedAt = nowUnix;
}

// ------------------------------------------------------------- fetching ----
// Chargement PROGRESSIF PAR DIFFICULTE  :
// ordre strict Extreme -> Insane -> Hard -> Medium -> Easy, puis les
// demons de difficulte inconnue en dernier. La difficulte connue
// localement (m_demonDifficulty, avant tout reseau) forme les vagues :
// chaque vague est affichee des sa detection, placee dans le classement
// final, puis ses tiers/noms manquants sont recuperes (plus difficiles
// de la vague d'abord) avant de passer a la difficulte inferieure. Une
// difficulte sans aucun niveau est sautee immediatement, sans attendre.
// Les donnees en ligne (liste Demonlist, comptes, records, submissions)
// sont recuperees a la premiere vague non vide ; les entrees en ligne
// d'une difficulte inferieure restent en attente jusqu'a leur vague.
// Execute sur un thread secondaire ; onUpdate est appele depuis ce thread,
// l'UI requeue sur le thread principal.

// Nom d'un niveau via le serveur GD officiel (recherche par ID, comme le
// jeu). Dernier recours quand ni les donnees locales, ni GDDL, ni le
// Integrated Demonlist ne donnent le nom : on n'affiche JAMAIS l'ID brut.
// Reponse : "1:<id>:2:<nom>:5:..." (verifie le 2026-12-30).
std::string fetchLevelNameFromGDServer(int levelId) {
    auto req = web::WebRequest();
    req.header("Content-Type", "application/x-www-form-urlencoded");
    req.bodyString("secret=Wmfd2893gb7&type=0&str=" + std::to_string(levelId)
                   + "&page=0&total=0");
    auto res = req.postSync("https://www.boomlings.com/database/getGJLevels21.php");
    if (!res.ok()) return "";
    auto text = res.string();
    if (text.isErr()) return "";
    std::string body = text.unwrap();
    // Premier niveau seulement, avant le '#'
    auto hash = body.find('#');
    if (hash != std::string::npos) body = body.substr(0, hash);
    // Paires cle:valeur separees par ':', cle 2 = nom, cle 1 = id
    size_t pos = 0;
    std::string foundId, foundName;
    while (pos < body.size()) {
        auto colon = body.find(':', pos);
        if (colon == std::string::npos) break;
        std::string key = body.substr(pos, colon - pos);
        auto next = body.find(':', colon + 1);
        // La valeur va jusqu'au prochain ':' suivi d'une cle numerique ;
        // approximation sure : les noms GD ne contiennent pas de ':'
        std::string value = next == std::string::npos
            ? body.substr(colon + 1) : body.substr(colon + 1, next - colon - 1);
        if (key == "1") foundId = value;
        if (key == "2") { foundName = value; break; }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    if (foundId == std::to_string(levelId)) return foundName;
    return "";
}

using FetchCallback = std::function<void(FetchResult const&, bool)>;

void fetchDemonsProgressive(std::string username,
                            std::vector<DemonEntry> localDemons,
                            bool ownProfile,
                            FetchCallback onUpdate) {
    loadPersistentCache();
    FetchResult out;
    std::map<int, DemonEntry> byLevel;       // vagues deja revelees
    std::map<int, DemonEntry> pendingOnline; // en ligne, vague pas encore venue
    std::map<int, int> placementToIngame;
    std::map<int, DemonEntry> listInfo;
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        for (auto const& [id, e] : g_listInfoCache) {
            listInfo[id] = e;
            placementToIngame[e.placement] = id;
        }
    }

    std::recursive_mutex mergeMutex;
    auto publish = [&](bool done) {
        std::lock_guard<std::recursive_mutex> plock(mergeMutex);
        out.demons.clear();
        for (auto const& [key, e] : byLevel) {
            // Aucun niveau unrated (0 stars) dans le classement :
            // ni liste, ni compteur, ni Usual Skill, ni Hardest.
            if (e.stars == 0 && e.placement <= 0) continue;
            out.demons.push_back(e);
        }
        sortDemons(out.demons);
        onUpdate(out, done);
    };
    auto mergeEntryTo = [&](std::map<int, DemonEntry>& target, DemonEntry e) {
        std::lock_guard<std::recursive_mutex> mlock(mergeMutex);
        if (e.levelId > 0 && listInfo.count(e.levelId)) {
            if (e.placement <= 0) e.placement = listInfo[e.levelId].placement;
            if (e.name.empty()) e.name = listInfo[e.levelId].name;
            e.difficultyRank = 5; // Integrated Demonlist = Extreme Demons
        }
        if (e.placement > 0) {
            e.difficultyRank = 5;
            e.stars = 10; // placement IDL (AREDL) = demon rated
        }
        // Niveau unrated (0 stars) : jamais fusionne dans le
        // classement (demande de Romi). S'il y etait deja (etoiles
        // apprises apres coup), on le retire.
        if (e.stars == 0) {
            int key0 = e.levelId > 0 ? e.levelId : -e.placement;
            target.erase(key0);
            return;
        }
        if (e.levelId > 0) {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            if (e.rating > 0) {
                g_ratingCache[e.levelId] = e.rating;
            } else {
                auto it = g_ratingCache.find(e.levelId);
                if (it != g_ratingCache.end()) e.rating = it->second;
            }
            if (!e.name.empty()) {
                g_nameCache[e.levelId] = e.name;
            } else {
                auto it = g_nameCache.find(e.levelId);
                if (it != g_nameCache.end()) e.name = it->second;
            }
            if (e.difficultyRank > 0) {
                auto it = g_difficultyCache.find(e.levelId);
                if (it == g_difficultyCache.end()
                    || e.difficultyRank > it->second) {
                    g_difficultyCache[e.levelId] = e.difficultyRank;
                } else {
                    e.difficultyRank = it->second;
                }
            } else {
                auto it = g_difficultyCache.find(e.levelId);
                if (it != g_difficultyCache.end()) e.difficultyRank = it->second;
            }
        }
        if (e.stars == 0) e.rating = 0; // non rated : pas de tier
        if (e.rating > 0) e.tierSearched = true;
        if (e.rating <= 0 && e.levelId > 0 && e.placement <= 0
            && e.stars != 0) {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            if (g_tierAbsentCache.count(e.levelId)) {
                e.tierSearched = true; // absence deja prouvee
            }
        }
        if (e.stars == 0) e.tierSearched = true; // rien a chercher
        int key = e.levelId > 0 ? e.levelId : -e.placement;
        auto it = target.find(key);
        if (it == target.end()) {
            target[key] = e;
        } else {
            if (it->second.placement <= 0) it->second.placement = e.placement;
            if (it->second.rating <= 0) it->second.rating = e.rating;
            if (it->second.name.empty()) it->second.name = e.name;
            if (it->second.stars < 0) it->second.stars = e.stars;
            else if (e.stars > 0) it->second.stars = e.stars;
            if (it->second.stars == 0) it->second.rating = 0;
            if (it->second.levelId <= 0) it->second.levelId = e.levelId;
            if (it->second.stars < 0) it->second.stars = e.stars;
            else if (e.stars > 0) it->second.stars = e.stars;
            if (it->second.stars == 0) it->second.rating = 0;
            it->second.tierSearched = it->second.tierSearched
                || e.tierSearched || it->second.rating > 0;
            // Demonlist sans tier : jamais "termine", le tier doit
            // encore etre cherche et affiche a cote du placement.
            if (it->second.placement > 0 && it->second.rating <= 0
                && it->second.stars != 0) {
                it->second.tierSearched = false;
            }
            it->second.difficultyRank = std::max(it->second.difficultyRank,
                                                 e.difficultyRank);
        }
    };
    auto mergeEntry = [&](DemonEntry e) { mergeEntryTo(byLevel, e); };
    // Une entree en ligne attend TOUJOURS son etape  : avant,
    // une entree de difficulte >= vague en cours etait fusionnee et
    // publiee immediatement, donc des pages entieres de submissions
    // pouvaient apparaitre d'un coup pendant le telechargement. Elle
    // va maintenant dans pendingOnline ; la boucle des vagues la
    // revele a son tour, par groupes de 12, tiers hauts d'abord, avec
    // le rythme de 200 ms entre etapes. Les doublons d'un demon deja
    // affiche sont absorbes sans etape supplementaire (voir plus bas).
    auto mergeOnlineEntry = [&](DemonEntry e, int /*currentRank*/) {
        int rank = e.difficultyRank;
        if (e.placement > 0) rank = 5;
        if (rank == 0 && e.levelId > 0) {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            auto it = g_difficultyCache.find(e.levelId);
            if (it != g_difficultyCache.end()) rank = it->second;
        }
        e.difficultyRank = rank;
        mergeEntryTo(pendingOnline, e);
    };

    auto publishLocked = [&]() {
        std::lock_guard<std::recursive_mutex> lock(mergeMutex);
        publish(false);
    };

    bool onlineFetched = false;
    int gddlUserId = 0;
    auto ensureOnlineData = [&](int currentRank) {
        if (onlineFetched) return;
        onlineFetched = true;

        // Liste Integrated Demonlist (AREDL) + compte GDDL, en parallele.
        // Vitesse placements et ids de comptes viennent du
        // cache persistant quand ils sont frais (placements < 6 h,
        // comptes < 24 h, meme pseudo) : zero requete pour eux.
        long long nowUnix = static_cast<long long>(std::time(nullptr));
        bool accountsCached = lower(g_cachedUsername) == lower(username)
            && g_accountsCachedAt > 0
            && nowUnix - g_accountsCachedAt < 24 * 3600
            && g_cachedGddlUserId >= 0;
        if (accountsCached) {
            gddlUserId = g_cachedGddlUserId;
        }
        bool demonlistStale = listInfo.empty()
            || g_demonlistCachedAt <= 0
            || nowUnix - g_demonlistCachedAt >= 6 * 3600;
        {
            std::vector<std::thread> workers;
            if (demonlistStale) {
                workers.emplace_back([&]() {
                    fetchIntegratedDemonlist();
                });
            }
            if (!accountsCached) workers.emplace_back([&]() {
                auto json = getJson("https://gdladder.com/api/user?limit=10&name="
                                    + urlEncode(username));
                if (json.isObject() && json.contains("data")) {
                    auto users = json["data"];
                    if (users.isArray()) {
                        for (auto const& u : users.asArray().unwrap()) {
                            if (lower(jStr(u, "name")) == lower(username)) {
                                gddlUserId = jInt(u, "id");
                                break;
                            }
                        }
                    }
                }
            });
            for (auto& t : workers) t.join();
        }
        if (!accountsCached) {
            g_cachedUsername = username;
            g_cachedGddlUserId = gddlUserId;
            g_accountsCachedAt = nowUnix;
        }
        out.demonlistFound = g_demonlistListLoaded
            || !listInfo.empty(); // placements IDL disponibles
        out.gddlFound = gddlUserId > 0;
        {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            for (auto const& [id, e] : g_listInfoCache) {
                listInfo[id] = e;
                placementToIngame[e.placement] = id;
            }
        }
        // Placements maintenant connus sur les vagues deja revelees :
        // les plus difficiles (Demonlist) passent en tete du classement.
        {
        std::lock_guard<std::recursive_mutex> lock(mergeMutex);
        for (auto* target : {&byLevel, &pendingOnline}) {
            for (auto& [key, e] : *target) {
                if (e.levelId > 0 && listInfo.count(e.levelId)) {
                    e.placement = listInfo[e.levelId].placement;
                    e.difficultyRank = 5;
                    e.stars = 10; // IDL = rated
                    if (e.name.empty()) e.name = listInfo[e.levelId].name;
                    // Tier GDDL a afficher a cote du placement IDL :
                    // jamais marque termine avant sa recherche.
                    if (e.rating <= 0) e.tierSearched = false;
                }
            }
        }
        }
        publish(false);

        // Submissions GDDL (les placements IDL sont deja appliques
        // aux entrees locales et en ligne via listInfo).
        // Les submissions d'une difficulte inferieure a la vague en cours
        // sont gardees en attente jusqu'a leur vague.
        {
            std::vector<std::thread> workers;
            if (gddlUserId > 0) {
                workers.emplace_back([&]() {
                    // Tiers les plus hauts d'abord  : submissions triees COTE SERVEUR par rating
                    // du niveau decroissant
                    // (sort=levelRating&sortDirection=desc, verifie en
                    // direct le 2026-12-30 : plus haut tier en premier).
                    // La premiere page (les 25 tiers les plus hauts) est
                    // recuperee et affichee seule, avant les suivantes ;
                    // les pages suivantes partent en lots paralleles de 6
                    // mais sont fusionnees et publiees strictement dans
                    // l'ordre des pages, donc des tiers hauts vers les
                    // tiers bas. Plafond 40 pages = 1000 submissions.
                    auto fetchPage = [&](int page) {
                        return getJson("https://gdladder.com/api/user/"
                                       + std::to_string(gddlUserId)
                                       + "/submissions?limit=25&page="
                                       + std::to_string(page)
                                       + "&sort=levelRating"
                                         "&sortDirection=desc");
                    };
                    auto mergePage = [&](matjson::Value const& sj) {
                        int count = 0;
                        if (!sj.isObject() || !sj.contains("submissions")) {
                            return count;
                        }
                        auto subs = sj["submissions"];
                        if (!subs.isArray()) return count;
                        count = static_cast<int>(subs.asArray().unwrap().size());
                        std::lock_guard<std::recursive_mutex> lock(mergeMutex);
                        for (auto const& sub : subs.asArray().unwrap()) {
                            if (jInt(sub, "progress") != 100) continue;
                            auto lv = sub["Level"];
                            DemonEntry e;
                            e.levelId = jInt(lv, "levelId");
                            if (e.levelId <= 0) continue;
                            e.rating = jDouble(lv, "rating");
                            if (lv.isObject() && lv.contains("Meta")) {
                                e.name = jStr(lv["Meta"], "name");
                                e.difficultyRank = difficultyRankFromString(
                                    jStr(lv["Meta"], "difficulty"));
                            }
                            mergeOnlineEntry(e, currentRank);
                        }
                        return count;
                    };

                    // Page 0 seule : les tiers les plus hauts, tout de suite
                    auto first = fetchPage(0);
                    int firstCount = mergePage(first);
                    publishLocked();
                    int total = jInt(first, "total");
                    int pageCount = total > 0
                        ? std::min(40, (total + 24) / 25) : 40;
                    log::info("My Demon Stats: submissions GDDL triees "
                              "tiers hauts d'abord, total {}, {} pages",
                              total, pageCount);
                    if (firstCount < 25) return;

                    // Pages restantes en pool parallele de 8  :
                    // fusionnees des leur arrivee ; l'ordre
                    // d'affichage reste tiers hauts d'abord car les
                    // entrees en ligne attendent leur etape et y sont
                    // triees par tier. La fenetre glissante GDDL
                    // protege de la limite de requetes.
                    std::atomic<int> nextPage{1};
                    std::vector<std::thread> pageWorkers;
                    int poolSize = std::min(8, pageCount - 1);
                    for (int i = 0; i < poolSize; i++) {
                        pageWorkers.emplace_back([&]() {
                            while (true) {
                                int page = nextPage.fetch_add(1);
                                if (page >= pageCount) break;
                                auto sj = fetchPage(page);
                                mergePage(sj);
                                publishLocked();
                            }
                        });
                    }
                    for (auto& t : pageWorkers) t.join();
                });
            }
            for (auto& t : workers) t.join();
        }
        publish(false);
        savePersistentCache(true);
    };

    // Tiers/noms manquants de la vague en cours (et des vagues
    // superieures arrivees en ligne), tiers les plus hauts d'abord
    //  : placement Demonlist croissant, puis tier estime
    // decroissant. Correction Unrated plus de plafond de
    // 200 ni de tentative unique. Chaque niveau passe par
    // fetchGddlLevel (reessais 429/5xx/reseau, reponse definitive
    // seulement pour conclure), dans le pool de 12 workers avec fenetre
    // glissante GDDL 90 requetes/minute . Un niveau
    // dont la recherche echoue encore reste "non resolu" : spinner,
    // et le balayage final + les reessais en arriere-plan le
    // reprennent au lieu d'afficher Unrated.
    std::map<int, int> enrichRounds; // niveau -> passages deja faits
    // Pool d'enrichissement NON BLOQUANT  : avant, chaque
    // etape attendait la fin de ses recherches de tiers (lots de 4
    // joins) avant que l'etape suivante apparaisse. Maintenant 12
    // workers traitent la file priorisee tiers hauts d'abord en
    // arriere-plan pendant que les etapes s'affichent ; chaque ligne
    // montre son spinner puis son tier des qu'il arrive.
    std::deque<int> enrichQueue;
    std::map<int, bool> enrichQueued;
    std::mutex enrichMutex;
    std::condition_variable enrichCv;
    std::condition_variable enrichIdleCv;
    int enrichActive = 0;
    bool enrichStop = false;
    std::vector<std::thread> enrichWorkers;
    std::atomic<bool> rankingPublishedDone{false};
    std::atomic<long long> lastEnrichPublishMs{0};
    std::function<void(int)> processEnrich = [&](int levelId) {
        bool needTier = false;
        bool needName = false;
        {
            std::lock_guard<std::recursive_mutex> lock(mergeMutex);
            auto it = byLevel.find(levelId);
            if (it == byLevel.end()) return;
            needTier = it->second.rating <= 0 && it->second.stars != 0
                && (!it->second.tierSearched
                    || it->second.placement > 0);
            needName = it->second.name.empty();
        }
        GddlLevelResult res;
        bool isDemonlist = false;
        {
            std::lock_guard<std::recursive_mutex> lock(mergeMutex);
            auto it = byLevel.find(levelId);
            if (it != byLevel.end()) isDemonlist = it->second.placement > 0;
        }
        if (needTier) res = fetchGddlLevel(levelId, isDemonlist);
        std::string name = res.name;
        if (needName && name.empty() && levelId > 3) {
            name = fetchLevelNameFromGDServer(levelId);
        }
        {
            std::lock_guard<std::recursive_mutex> lock(mergeMutex);
            auto it = byLevel.find(levelId);
            if (it == byLevel.end()) return;
            // Unrated seulement si absence PROUVEE : echec
            // reseau/429 = tierSearched reste false, spinner.
            if (res.definitive || res.rating > 0) {
                it->second.tierSearched = true;
            }
            if (res.rating > 0) it->second.rating = res.rating;
            if (it->second.name.empty() && !name.empty()) {
                it->second.name = name;
                std::lock_guard<std::mutex> clock(g_cacheMutex);
                g_nameCache[levelId] = name;
            }
            if (res.difficultyRank > it->second.difficultyRank) {
                it->second.difficultyRank = res.difficultyRank;
            }
        }
        // Publication regroupee : au plus ~8 fois/seconde.
        long long nowMs = std::chrono::duration_cast<
            std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
        long long prev = lastEnrichPublishMs.load();
        if (nowMs - prev >= 120
            && lastEnrichPublishMs.compare_exchange_strong(prev, nowMs)) {
            publish(rankingPublishedDone.load());
        }
    };
    auto startEnrichPool = [&]() {
        if (!enrichWorkers.empty()) return;
        for (int i = 0; i < 12; i++) {
            enrichWorkers.emplace_back([&]() {
                while (true) {
                    int levelId = 0;
                    {
                        std::unique_lock<std::mutex> lock(enrichMutex);
                        enrichCv.wait(lock, [&]() {
                            return enrichStop || !enrichQueue.empty();
                        });
                        if (enrichStop && enrichQueue.empty()) return;
                        levelId = enrichQueue.front();
                        enrichQueue.pop_front();
                        enrichActive++;
                    }
                    processEnrich(levelId);
                    {
                        std::lock_guard<std::mutex> lock(enrichMutex);
                        enrichQueued.erase(levelId);
                        enrichActive--;
                        if (enrichQueue.empty() && enrichActive == 0) {
                            enrichIdleCv.notify_all();
                        }
                    }
                }
            });
        }
    };
    auto waitEnrichIdle = [&]() {
        std::unique_lock<std::mutex> lock(enrichMutex);
        enrichIdleCv.wait(lock, [&]() {
            return enrichQueue.empty() && enrichActive == 0;
        });
    };
    auto stopEnrichPool = [&]() {
        {
            std::lock_guard<std::mutex> lock(enrichMutex);
            enrichStop = true;
        }
        enrichCv.notify_all();
        for (auto& t : enrichWorkers) {
            if (t.joinable()) t.join();
        }
        enrichWorkers.clear();
    };
    auto enrichMissing = [&](int currentRank, bool finalSweep = false) {
        std::vector<int> missing;
        std::lock_guard<std::recursive_mutex> collectLock(mergeMutex);
        for (auto const& [key, e] : byLevel) {
            if (e.levelId <= 0) continue;
            bool tierUnknown = e.rating <= 0 && e.stars != 0
                && (!e.tierSearched || e.placement > 0);
            if (!tierUnknown && !e.name.empty()) continue;
            // Pendant les vagues, un niveau deja tente sans reponse
            // definitive attend le balayage final (pas de rafale de
            // reessais a chaque etape) ; le balayage final, lui,
            // reprend TOUT niveau non resolu, quelle que soit sa
            // difficulte ou la facon dont il est arrive (absorbe en
            // ligne, vague inconnue, plafond d'avant, etc.).
            if (!finalSweep && enrichRounds.count(e.levelId)) continue;
            if (!finalSweep && currentRank > 0
                && e.difficultyRank < currentRank) continue;
            missing.push_back(e.levelId);
        }
        std::sort(missing.begin(), missing.end(), [&](int a, int b) {
            auto const& ea = byLevel[a];
            auto const& eb = byLevel[b];
            if ((ea.placement > 0) != (eb.placement > 0)) return ea.placement > 0;
            if (ea.placement > 0 && eb.placement > 0) {
                return ea.placement < eb.placement;
            }
            double pa = priorityTier(ea), pb = priorityTier(eb);
            if (pa != pb) return pa > pb;
            if (ea.difficultyRank != eb.difficultyRank) {
                return ea.difficultyRank > eb.difficultyRank;
            }
            if (ea.rating != eb.rating) return ea.rating > eb.rating;
            return a < b;
        });
        for (int id : missing) enrichRounds[id]++;
        if (!missing.empty()) {
            auto const& head = byLevel[missing.front()];
            log::info("My Demon Stats: recherche GDDL tiers hauts "
                      "d'abord (vague {}{}), {} niveaux, premier : {} "
                      "(tier estime {:.2f})",
                      currentRank, finalSweep ? ", balayage final" : "",
                      missing.size(),
                      head.name.empty() ? "?" : head.name,
                      priorityTier(head));
        }
        // Soumission au pool, sans attendre : l'etape suivante
        // s'affiche pendant que les tiers arrivent (spinner par
        // ligne). L'ordre de la file est tiers hauts d'abord.
        if (!missing.empty()) {
            startEnrichPool();
            {
                std::lock_guard<std::mutex> lock(enrichMutex);
                for (int id : missing) {
                    if (!enrichQueued.count(id)) {
                        enrichQueued[id] = true;
                        enrichQueue.push_back(id);
                    }
                }
            }
            enrichCv.notify_all();
        }
    };

    // Vagues locales par difficulte connue avant tout reseau.
    std::map<int, std::vector<DemonEntry>> localWaves;
    for (auto const& e : localDemons) {
        localWaves[std::clamp(e.difficultyRank, 0, 5)].push_back(e);
    }

    // ---- Rythme visible etape par etape  ----
    // Cause du "tout d'un coup" signale par les vagues par
    // difficulte existaient, mais aucune pause ne les separait. Des
    // que les tiers etaient en cache (2e ouverture) ou arrivaient en
    // parallele, Hard, Medium et Easy se publiaient en quelques
    // millisecondes et l'UI les reconstruisait d'un bloc. Maintenant :
    // chaque etape (au plus kRevealChunkSize demons d'une difficulte,
    // tiers hauts d'abord) reste affichee au moins kRevealStepMs avant
    // la suivante, cache ou pas. Le reseau d'une etape compte dans ce
    // delai, donc on n'ajoute jamais d'attente par-dessus un vrai
    // chargement. Le compteur, l'Usual Skill et le Hardest se
    // mettent a jour a chaque etape via publish().
    auto lastReveal = std::chrono::steady_clock::now();
    bool hasRevealed = false;
    auto paceBeforeReveal = [&]() {
        if (hasRevealed) {
            std::this_thread::sleep_until(
                lastReveal + std::chrono::milliseconds(kRevealStepMs));
        }
        hasRevealed = true;
        lastReveal = std::chrono::steady_clock::now();
    };

    // Revele des candidats par groupes de kRevealChunkSize, tiers les
    // plus hauts d'abord, une etape a la fois. Apres chaque groupe, ses
    // tiers/noms manquants sont recuperes (spinner visible pendant ce
    // temps) avant que le groupe suivant apparaisse. afterFirstChunk
    // sert a lancer les donnees en ligne juste apres la premiere
    // etape affichee, sans retarder les plus difficiles.
    std::function<void(std::vector<DemonEntry>, int,
                       std::function<void()>)> revealChunked =
        [&](std::vector<DemonEntry> candidates, int rank,
            std::function<void()> afterFirstChunk) {
            sortRevealCandidates(candidates);
            for (size_t base = 0; base < candidates.size();
                 base += kRevealChunkSize) {
                paceBeforeReveal();
                size_t count = std::min(kRevealChunkSize,
                                        candidates.size() - base);
                for (size_t i = 0; i < count; i++) {
                    mergeEntry(candidates[base + i]);
                }
                log::info("My Demon Stats: etape {} (rang {}) : +{} "
                          "demons, {} affiches au total",
                          difficultyRankName(rank), rank, count,
                          byLevel.size());
                publish(false);
                if (base == 0 && afterFirstChunk) afterFirstChunk();
                // Tiers/noms de cette etape avant la suivante
                enrichMissing(rank);
                publish(false);
            }
        };

    // Sort de pendingOnline les entrees d'un rang donne. Les doublons
    // d'un demon deja affiche sont absorbes tout de suite (mise a jour
    // du tier/nom, pas une nouvelle etape) ; les doublons d'un candidat
    // local pas encore revele enrichissent ce candidat (rating connu,
    // donc tri tiers hauts d'abord exact) au lieu d'apparaitre en plus.
    auto extractPending = [&](int rank,
                              std::vector<DemonEntry>* localCandidates) {
        std::lock_guard<std::recursive_mutex> lock(mergeMutex);
        std::vector<DemonEntry> out;
        bool absorbed = false;
        for (auto it = pendingOnline.begin(); it != pendingOnline.end();) {
            if (it->second.difficultyRank != rank && rank != 0) {
                ++it;
                continue;
            }
            int key = it->first;
            if (byLevel.count(key)) {
                mergeEntry(it->second);
                absorbed = true;
                it = pendingOnline.erase(it);
                continue;
            }
            bool mergedIntoLocal = false;
            if (localCandidates) {
                for (auto& cand : *localCandidates) {
                    int candKey = cand.levelId > 0 ? cand.levelId
                                                   : -cand.placement;
                    if (candKey != key) continue;
                    if (cand.placement <= 0) {
                        cand.placement = it->second.placement;
                    }
                    if (cand.rating <= 0) cand.rating = it->second.rating;
                    if (cand.name.empty()) cand.name = it->second.name;
                    if (cand.stars < 0) cand.stars = it->second.stars;
                    else if (it->second.stars > 0)
                        cand.stars = it->second.stars;
                    if (cand.stars == 0) cand.rating = 0;
                    cand.tierSearched = cand.tierSearched
                        || it->second.tierSearched || cand.rating > 0;
                    if (cand.placement > 0 && cand.rating <= 0
                        && cand.stars != 0) {
                        cand.tierSearched = false;
                    }
                    cand.difficultyRank = std::max(
                        cand.difficultyRank, it->second.difficultyRank);
                    mergedIntoLocal = true;
                    break;
                }
            }
            if (!mergedIntoLocal) out.push_back(it->second);
            it = pendingOnline.erase(it);
        }
        if (absorbed) publish(false);
        return out;
    };

    // Revele, du rang le plus haut au plus bas, les entrees en ligne
    // d'un rang strictement superieur a currentRank (arrivees pendant
    // le telechargement en ligne, ex. un Extreme alors que la premiere
    // vague locale etait Insane) : les plus difficiles passent avant
    // de continuer vers les plus faciles.
    std::function<void(int)> revealPendingAbove = [&](int currentRank) {
        for (int rank = 5; rank > currentRank; rank--) {
            auto pending = extractPending(rank, nullptr);
            if (!pending.empty()) revealChunked(pending, rank, nullptr);
        }
    };

    // Donnees en ligne en PARALLELE des vagues locales  :
    // avant, ensureOnlineData bloquait apres la premiere etape le
    // temps de tout telecharger. Maintenant il tourne sur son
    // thread pendant que les etapes locales s'affichent ; ses
    // entrees attendent leur etape a la fin, rangs hauts d'abord.
    std::thread onlineThread;
    auto startOnline = [&](int rank) {
        if (onlineFetched) return;
        onlineThread = std::thread([&, rank]() {
            ensureOnlineData(rank);
        });
    };
    auto joinOnline = [&]() {
        if (onlineThread.joinable()) onlineThread.join();
    };
    // Aucun demon local : les donnees en ligne forment les vagues.
    if (localDemons.empty()) {
        startOnline(5);
        joinOnline();
    } else {
        startOnline(5);
    }

    // Ordre strict demande par Extreme, Insane, Hard, Medium,
    // Easy, puis difficulte inconnue, etape par etape. Vague vide =
    // sautee immediatement, sans pause.
    for (int rank = 5; rank >= 0; rank--) {
        auto candidates = localWaves[rank];
        auto pending = extractPending(rank, &candidates);
        candidates.insert(candidates.end(), pending.begin(), pending.end());
        if (candidates.empty()) {
            // Premiere vague non vide pas encore trouvee et rien en
            // local : les donnees en ligne ont deja ete lancees plus
            // haut si localDemons est vide ; sinon on descend sans
            // attendre le reseau, les plus difficiles locaux d'abord.
            if (rank == 0) {
                joinOnline();
                revealPendingAbove(0);
                auto rest = extractPending(0, nullptr);
                if (!rest.empty()) revealChunked(rest, 0, nullptr);
            }
            continue;
        }
        revealChunked(candidates, rank, nullptr);
    }

    // Donnees en ligne terminees : leurs entrees rejoignent le
    // classement etape par etape, rangs hauts d'abord.
    joinOnline();
    // Securite : rien ne doit rester en attente a la fin, mais toujours
    // etape par etape, rangs hauts d'abord.
    for (int rank = 5; rank >= 0; rank--) {
        auto rest = extractPending(rank, nullptr);
        if (!rest.empty()) revealChunked(rest, rank, nullptr);
    }
    {
        std::lock_guard<std::recursive_mutex> lock(mergeMutex);
        pendingOnline.clear();
    }

    // Balayage final + fin non bloquante  : la liste est
    // complete, on declare le chargement termine TOUT DE SUITE
    // (avant, deux passages + attente de 3 s retardaient la fin et
    // l'Usual Skill). Les tiers encore non resolus continuent en
    // arriere-plan dans le pool, spinner par ligne, jamais Unrated
    // a tort, et chaque arrivee met la page a jour en direct.
    enrichMissing(0, true);
    rankingPublishedDone = true;
    publish(true);
    savePersistentCache(true);
    for (int round = 0; round < 3; round++) {
        waitEnrichIdle();
        publish(true);
        savePersistentCache(true);
        int unresolved = 0;
        {
            std::lock_guard<std::recursive_mutex> lock(mergeMutex);
            for (auto const& [key, e] : byLevel) {
                if (e.levelId > 0 && e.rating <= 0 && e.stars != 0
                    && (!e.tierSearched || e.placement > 0)) {
                    unresolved++;
                }
            }
        }
        if (unresolved == 0) break;
        log::warn("My Demon Stats: {} tiers encore non resolus "
                  "(spinner, reessai arriere-plan, pas Unrated)",
                  unresolved);
        if (round == 2) break;
        std::this_thread::sleep_for(
            std::chrono::milliseconds(4000 * (round + 1)));
        enrichMissing(0, true);
    }
    stopEnrichPool();

    if (ownProfile && !localDemons.empty()) {
        out.note = "Detected locally from your game data (like the search filters).";
    } else if (ownProfile && localDemons.empty()) {
        out.note = "No completed demon found in your local game data. "
                   "Showing GDDL data only.";
    } else if (!out.gddlFound) {
        out.note = "No GDDL account found for this username. "
                   "GD servers do not expose another player's demon list, "
                   "so only public submissions can be shown.";
    }
    publish(true);
}

// Usual Skill : somme des ratings GDDL EXACTS (avec decimales) des 5
// premiers, TOUJOURS divisee par 5, meme si le joueur a moins de 5
// demons .
double playerSkill(std::vector<DemonEntry> const& demons, int& usedCount) {
    usedCount = std::min<int>(5, static_cast<int>(demons.size()));
    if (usedCount == 0) return 0.0;
    double sum = 0;
    for (int i = 0; i < usedCount; i++) sum += demons[i].rating;
    return sum / 5.0;
}

// ------------------------------------------------- demons locaux (soi) ----
// Meme source que les filtres de recherche du jeu : GameLevelManager
// connait les niveaux completes localement (getCompletedLevels), les
// niveaux sauvegardes et les niveaux en ligne deja charges, avec leur
// pourcentage normal. On garde les demons a 100%.
std::vector<DemonEntry> collectLocalDemons() {
    std::map<int, DemonEntry> found;
    std::map<int, int> foundQuality; // nom/etoiles connus = source fiable
    auto* glm = GameLevelManager::sharedState();
    if (!glm) return {};

    auto consider = [&](GJGameLevel* lv) {
        if (!lv) return;
        int id = lv->m_levelID.value();
        if (id <= 0) return;
        bool isDemon = lv->m_demon.value() > 0;
        // Officiels : Clubstep 14, ToE2 18, Deadlocked 20 (ids internes)
        bool official = (id == 14 || id == 18 || id == 20);
        if (!isDemon && !official) return;
        if (lv->getNormalPercent() < 100) return;
        DemonEntry e;
        e.name = lv->m_levelName;
        // Etoiles fiables seulement si le niveau est vraiment connu
        // (nom present) : un stub connu par son seul % a 0 etoile
        // par defaut, ce n'est pas un niveau non rated.
        e.stars = e.name.empty() ? -1 : lv->m_stars.value();
        // Difficulte connue localement, avant tout reseau : c'est elle
        // qui forme les vagues Extreme -> Insane -> Hard -> Medium ->
        // Easy . Piege : un niveau connu seulement par son %
        // local arrive sans nom ni etoiles avec m_demonDifficulty a sa
        // valeur par defaut (4 = Medium) : on le classe alors en
        // difficulte inconnue, sauf si le niveau sauvegarde la donne.
        int quality = (e.name.empty() ? 0 : 2)
                    + (lv->m_stars.value() > 0 ? 1 : 0);
        e.difficultyRank = difficultyRankFromGDValue(lv->m_demonDifficulty);
        if (e.name.empty() && lv->m_stars.value() <= 0) {
            e.difficultyRank = 0;
            if (auto* saved = glm->getSavedLevel(id)) {
                if (!saved->m_levelName.empty()) {
                    e.name = saved->m_levelName;
                    e.stars = saved->m_stars.value();
                    e.difficultyRank = difficultyRankFromGDValue(
                        saved->m_demonDifficulty);
                    quality = 2;
                }
            }
        }
        if (official) {
            e.stars = 10;
            // GDDL reference les officiels sous les ids 1/2/3
            e.levelId = (id == 14) ? 1 : (id == 18) ? 2 : 3;
            e.rating = (id == 14) ? 2.84 : (id == 18) ? 3.06 : 4.67;
            // Officiels : affiches Easy Demon sur le profil (et
            // difficulty "easy" cote GDDL, verifie) -> vague Easy.
            e.difficultyRank = 1;
            quality = 3;
            if (e.name.empty()) {
                e.name = (id == 14) ? "Clubstep"
                       : (id == 18) ? "Theory of Everything 2" : "Deadlocked";
            }
        } else {
            e.levelId = id;
            if (e.name.empty()) {
                // Les demons completes connus seulement par leur % local
                // arrivent parfois sans nom : le niveau sauvegarde, lui,
                // le connait.
                if (auto* saved = glm->getSavedLevel(id)) {
                    e.name = saved->m_levelName;
                }
            }
        }
        auto it = found.find(e.levelId);
        if (it == found.end()) {
            found[e.levelId] = e;
            foundQuality[e.levelId] = quality;
        } else {
            // Meme niveau vu par plusieurs sources : la source la plus
            // complete (nom/etoiles) donne la difficulte, pas un
            // doublon sans nom a la valeur par defaut.
            if (it->second.name.empty()) it->second.name = e.name;
            if (quality > foundQuality[e.levelId]) {
                it->second.difficultyRank = e.difficultyRank;
                foundQuality[e.levelId] = quality;
            } else if (it->second.difficultyRank == 0) {
                it->second.difficultyRank = e.difficultyRank;
            }
        }
    };

    if (auto* completed = glm->getCompletedLevels(false)) {
        for (auto* lv : CCArrayExt<GJGameLevel*>(completed)) consider(lv);
    }
    if (auto* completedOrb = glm->getCompletedLevels(true)) {
        for (auto* lv : CCArrayExt<GJGameLevel*>(completedOrb)) consider(lv);
    }
    if (auto* saved = glm->getSavedLevels(false, -1)) {
        for (auto* lv : CCArrayExt<GJGameLevel*>(saved)) consider(lv);
    }
    if (glm->m_onlineLevels) {
        auto* keys = glm->m_onlineLevels->allKeys();
        if (keys) {
            for (auto* k : CCArrayExt<CCObject*>(keys)) {
                if (auto* lv = typeinfo_cast<GJGameLevel*>(
                        glm->m_onlineLevels->objectForKey(
                            static_cast<CCString*>(k)->getCString()))) {
                    consider(lv);
                }
            }
        }
    }
    // Niveaux officiels demons, explicitement
    for (int mainId : {14, 18, 20}) {
        consider(glm->getMainLevel(mainId, true));
    }

    // Tiers/noms/placements deja connus (cache persistant ) :
    // le premier affichage montre deja les vrais tiers, sans
    // attendre le reseau.
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        for (auto& [id, e] : found) {
            auto ri = g_ratingCache.find(id);
            if (ri != g_ratingCache.end() && ri->second > 0) {
                e.rating = ri->second;
                e.tierSearched = true;
            }
            if (e.stars == 0) { e.rating = 0; e.tierSearched = true; }
            else if (e.placement <= 0 && g_tierAbsentCache.count(id))
                e.tierSearched = true;
            if (e.name.empty()) {
                auto ni = g_nameCache.find(id);
                if (ni != g_nameCache.end()) e.name = ni->second;
            }
            auto li = g_listInfoCache.find(id);
            if (li != g_listInfoCache.end()
                && li->second.placement > 0) {
                e.placement = li->second.placement;
                e.difficultyRank = 5;
                e.stars = 10; // placement IDL = demon rated
                if (e.name.empty()) e.name = li->second.name;
                if (e.rating <= 0)
                    e.tierSearched = false; // tier IDL a chercher
            }
        }
    }
    std::vector<DemonEntry> out;
    std::map<int, int> waveCounts;
    for (auto& [id, e] : found) {
        // Aucun niveau unrated (0 stars) dans My Demon Stats,
        // sauf placement IDL prouvant un demon rated.
        if (e.stars == 0 && e.placement <= 0) continue;
        out.push_back(e);
        waveCounts[std::clamp(e.difficultyRank, 0, 5)]++;
    }
    log::info("My Demon Stats: {} demons locaux detectes "
              "(Extreme {}, Insane {}, Hard {}, Medium {}, Easy {}, "
              "inconnue {})",
              out.size(), waveCounts[5], waveCounts[4], waveCounts[3],
              waveCounts[2], waveCounts[1], waveCounts[0]);
    return out;
}

// ------------------------------------------------------------------ page ----
// Menu des boutons play dans la liste . Un CCMenu dans un
// ScrollLayer recoit les touches meme pour les boutons hors de la zone
// visible de la liste (ils sont seulement clippes visuellement) : on
// refuse donc toute touche hors du rectangle ecran de la liste, pour
// qu'un bouton play defile au-dessus ne vole jamais un tap sur
// l'en-tete, le titre ou le bouton retour.
class PlayButtonsMenu : public CCMenu {
public:
    CCRect m_clipRect; // rectangle monde de la liste
    static PlayButtonsMenu* create(CCRect clipRect) {
        auto ret = new PlayButtonsMenu();
        if (ret && ret->init()) {
            ret->m_clipRect = clipRect;
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
    bool ccTouchBegan(CCTouch* touch, CCEvent* event) override {
        if (!m_clipRect.containsPoint(touch->getLocation())) return false;
        return CCMenu::ccTouchBegan(touch, event);
    }
};

class DemonStatsLayer : public CCLayer {
protected:
    std::string m_username;
    CCLabelBMFont* m_statusLabel = nullptr;
    CCLabelBMFont* m_skillLabel = nullptr;
    CCLabelBMFont* m_hardestLabel = nullptr;
    // Spinners  : pour toute valeur qui charge
    // encore (Usual Skill, Hardest, compteur au depart), le petit
    // truc qui tourne a sa place, jamais de texte provisoire "..."
    // ni de fausse valeur presentee comme finale.
    LoadingSpinner* m_skillSpinner = nullptr;
    LoadingSpinner* m_hardestSpinner = nullptr;
    LoadingSpinner* m_statusSpinner = nullptr;
    float m_headerRightX = 0.f;
    float m_hardestMaxW = 190.f;
    ScrollLayer* m_scroll = nullptr;
    // Recherche dans le classement  :
    // champ "Search...", filtre par nom au fur et a mesure, chaque
    // resultat garde son rang d'origine dans le classement complet.
    TextInput* m_searchInput = nullptr;
    CCMenuItemSpriteExtra* m_clearSearchBtn = nullptr;
    std::string m_searchQuery;
    // Recherche par rang (demande de Romi) : taper un nombre
    // (ex. 12 ou #12) dirige directement vers ce rang du
    // classement, liste complete conservee, ligne centree et
    // clignotante. Un seul saut par saisie, ensuite la liste
    // reste sous le controle du doigt.
    std::string m_rankJumpQuery;
    bool m_rankJumpDone = false;
    double m_rankBlinkUntil = 0;
    FetchResult m_lastResult;
    bool m_lastLoading = true;
    bool m_hasResult = false;
    bool m_forceScrollTop = false;
    bool m_alive = true;
    bool m_shownOnce = false;
    int m_rankingListenerId = 0;
    // Clic sur le rang  : niveau a montrer dans le classement,
    // defilement jusqu'a lui une seule fois, ligne qui clignote
    // quelques secondes (vert complete / rouge provisoire).
    HighlightTarget m_highlight;
    bool m_highlightScrolled = false;
    float m_highlightScrollOffset = -1.f;
    double m_highlightBlinkUntil = 0;

    bool init(std::string username, bool ownProfile,
              HighlightTarget highlight = {}) {
        if (!CCLayer::init()) return false;
        m_username = username;
        m_highlight = highlight;
        // Ouverture via le rang : recherche vide pour que le niveau
        // vise soit forcement visible dans la liste.
        m_searchQuery.clear();
        auto win = CCDirector::sharedDirector()->getWinSize();

        // Fond
        auto bg = CCSprite::create("GJ_gradientBG.png");
        if (bg) {
            bg->setScaleX(win.width / bg->getContentSize().width);
            bg->setScaleY(win.height / bg->getContentSize().height);
            bg->setPosition({win.width / 2, win.height / 2});
            bg->setColor({40, 20, 70});
            this->addChild(bg, -2);
        }

        // Bouton retour : petit, coin haut-gauche, loin du titre et du skill
        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        auto backSpr = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png");
        if (backSpr) {
            backSpr->setScale(0.8f);
            auto backBtn = CCMenuItemSpriteExtra::create(
                backSpr, this, menu_selector(DemonStatsLayer::onBack));
            backBtn->setPosition({std::max(28.f, win.width * 0.04f + 16.f), win.height - 26});
            menu->addChild(backBtn);
        }
        this->addChild(menu, 10);

        // ---- Mise en page cadree dans l'ecran (correction ) ----
        // Cause du bug ScrollLayer Geode est ancre au CENTRE
        // (0.5, 0.5) par defaut, mais le code le positionnait comme un
        // coin bas-gauche : la liste partait a moitie hors ecran.
        // Ici tout est calcule depuis la taille reelle de l'ecran, avec
        // marges sures, et chaque element est ancre explicitement.
        float margin = std::clamp(win.width * 0.04f, 12.f, 36.f);
        float headerH = 114.f;                // retour + titre + skill + hardest + statut + recherche
        float listTop = win.height - headerH;
        float listBottom = margin;
        float listW = std::max(200.f, std::min(win.width - margin * 2.f, 520.f));
        float listH = std::max(80.f, listTop - listBottom);
        float listX = (win.width - listW) / 2.f;

        // Cadre visible de la liste, exactement aux memes bornes
        auto panel = CCLayerColor::create(ccc4(0, 0, 0, 110), listW, listH);
        panel->setAnchorPoint({0.f, 0.f});
        panel->ignoreAnchorPointForPosition(false);
        panel->setPosition({listX, listBottom});
        this->addChild(panel, 3);

        m_scroll = ScrollLayer::create({listW, listH});
        // Glisser la liste annule le tap sur un bouton play  :
        // seul un vrai tap ouvre le niveau, le doigt qui defile ne
        // declenche rien.
        m_scroll->setStealingTouches(true);
        m_scroll->setAnchorPoint({0.f, 0.f}); // coin bas-gauche explicite
        m_scroll->ignoreAnchorPointForPosition(false);
        m_scroll->setPosition({listX, listBottom});
        this->addChild(m_scroll, 4);

        // Usual Skill : coin haut-droit, ancre a droite, borne en
        // largeur. Largeur reservee sur un exemple complet pour que
        // le titre ne touche jamais la valeur finale ; tant qu'elle
        // charge, "Usual Skill:" + spinner .
        m_headerRightX = win.width - margin;
        m_skillLabel = CCLabelBMFont::create("Usual Skill: 00.00", "goldFont.fnt");
        m_skillLabel->setAnchorPoint({1.f, 0.5f});
        float skillMaxW = std::min(190.f, win.width * 0.34f);
        float skillScale = 0.62f;
        if (m_skillLabel->getContentSize().width * skillScale > skillMaxW) {
            skillScale = skillMaxW / m_skillLabel->getContentSize().width;
        }
        m_skillLabel->setScale(skillScale);
        m_skillLabel->setString("Usual Skill:");
        m_skillLabel->setPosition({m_headerRightX - 26.f, win.height - 24});
        this->addChild(m_skillLabel, 5);
        m_skillSpinner = LoadingSpinner::create(16.f);
        m_skillSpinner->setPosition({m_headerRightX - 11.f, win.height - 24});
        this->addChild(m_skillSpinner, 5);
        float skillW = m_skillLabel->getContentSize().width * skillScale;

        // Hardest  : sous l'Usual Skill,
        // "Hardest: <nom du top 1>", ancre a droite comme le skill,
        // borne a la meme largeur pour ne toucher ni le titre ni la
        // liste ni sortir de l'ecran.
        m_hardestMaxW = skillMaxW;
        m_hardestLabel = CCLabelBMFont::create("Hardest:", "goldFont.fnt");
        m_hardestLabel->setAnchorPoint({1.f, 0.5f});
        m_hardestLabel->setScale(0.52f);
        m_hardestLabel->setPosition({m_headerRightX - 26.f, win.height - 45});
        this->addChild(m_hardestLabel, 5);
        m_hardestSpinner = LoadingSpinner::create(16.f);
        m_hardestSpinner->setPosition({m_headerRightX - 11.f, win.height - 45});
        this->addChild(m_hardestSpinner, 5);

        // Titre : entre le bouton retour (gauche) et le skill (droite),
        // borne pour ne jamais toucher ni l'un ni l'autre
        auto title = CCLabelBMFont::create(
            ("My Demon Stats - " + sanitizeForFont(m_username)).c_str(), "bigFont.fnt");
        float titleLeft = margin + 52.f;                    // place du retour
        float titleRight = win.width - margin - skillW - 12.f;
        float maxTitleW = std::max(80.f, titleRight - titleLeft);
        float titleScale = 0.62f;
        if (title->getContentSize().width * titleScale > maxTitleW) {
            titleScale = maxTitleW / title->getContentSize().width;
        }
        title->setScale(titleScale);
        title->setPosition({(titleLeft + titleRight) / 2.f, win.height - 24});
        this->addChild(title, 5);

        // Statut / chargement : ligne sous l'en-tete, bornee a l'ecran
        // Compteur : pas de faux "0" au depart  ; spinner
        // tant que rien n'est encore connu, puis le compteur monte
        // progressivement etape par etape.
        m_statusLabel = CCLabelBMFont::create("", "chatFont.fnt");
        m_statusLabel->setScale(0.8f);
        m_statusLabel->setPosition({win.width / 2, win.height - 65});
        this->addChild(m_statusLabel, 5);
        m_statusSpinner = LoadingSpinner::create(16.f);
        m_statusSpinner->setPosition({win.width / 2, win.height - 65});
        this->addChild(m_statusSpinner, 5);

        // Recherche  : ligne dediee sous le compteur, centree
        // sur la largeur de la liste, sans toucher titre, Average
        // Skill, Hardest, compteur ni bouton retour. Bouton effacer
        // (X) a droite du champ, visible seulement si une recherche
        // est en cours, pour revenir a la liste complete.
        float searchY = win.height - 94.f;
        float searchW = std::max(160.f, std::min(listW - 44.f, 360.f));
        float searchCX = win.width / 2.f - 16.f;
        m_searchInput = TextInput::create(
            searchW, "Search name or #rank...", "chatFont.fnt");
        if (m_searchInput) {
            m_searchInput->setPosition({searchCX, searchY});
            m_searchInput->setMaxCharCount(40);
            m_searchInput->setCommonFilter(CommonFilter::Text);
            m_searchInput->setCallback([this](std::string const& value) {
                m_searchQuery = value;
                if (m_clearSearchBtn) {
                    m_clearSearchBtn->setVisible(!m_searchQuery.empty());
                }
                // Nouvelle recherche = retour en haut de la liste
                // filtree (action de l'utilisateur, pas le chargement).
                m_forceScrollTop = true;
                if (m_hasResult) showResult(m_lastResult, m_lastLoading);
            });
            this->addChild(m_searchInput, 6);
        }
        auto clearSpr = CCSprite::createWithSpriteFrameName("GJ_closeBtn_001.png");
        if (clearSpr) {
            float clearH = clearSpr->getContentSize().height;
            if (clearH > 0) clearSpr->setScale(24.f / clearH);
            m_clearSearchBtn = CCMenuItemSpriteExtra::create(
                clearSpr, this,
                menu_selector(DemonStatsLayer::onClearSearch));
            m_clearSearchBtn->setPosition(
                {searchCX + searchW / 2.f + 18.f, searchY});
            m_clearSearchBtn->setVisible(false);
            menu->addChild(m_clearSearchBtn);
        }

        this->setKeypadEnabled(true);

        // Chargement : pour son propre profil, on reutilise le
        // prechargement progressif en arriere-plan  : la partie deja chargee s'affiche immediatement,
        // le reste continue d'arriver etape par etape via le listener,
        // sans relancer un chargement depuis zero. Si le classement
        // est deja entierement precharge, la page s'ouvre prete.
        std::vector<DemonEntry> localDemons;
        if (ownProfile) {
            if (!g_latestRanking.empty() || g_rankingDone) {
                FetchResult preloaded;
                preloaded.demons = g_latestRanking;
                this->showResult(preloaded, !g_rankingDone);
                log::info("My Demon Stats: page ouverte sur classement "
                          "precharge ({} demons, termine={})",
                          g_latestRanking.size(), g_rankingDone);
            } else {
                // Rien encore precharge : premiere etape locale
                // immediate (plus difficiles d'abord), la suite arrive
                // par le prechargement progressif.
                localDemons = collectLocalDemons();
                if (!localDemons.empty()) {
                    FetchResult initial;
                    for (int rank = 5; rank >= 0
                         && initial.demons.empty(); rank--) {
                        for (auto const& e : localDemons) {
                            if (std::clamp(e.difficultyRank, 0, 5)
                                == rank) {
                                initial.demons.push_back(e);
                            }
                        }
                    }
                    sortRevealCandidates(initial.demons);
                    if (initial.demons.size() > kRevealChunkSize) {
                        initial.demons.resize(kRevealChunkSize);
                    }
                    sortDemons(initial.demons);
                    this->showResult(initial, true);
                }
            }
            Ref<DemonStatsLayer> self = this;
            m_rankingListenerId = addRankingListener(
                [self](std::vector<DemonEntry> const& demons, bool done) {
                    if (self && self->m_alive) {
                        FetchResult snapshot;
                        snapshot.demons = demons;
                        self->showResult(snapshot, !done);
                    }
                });
            ensureRankFetch();
            return true;
        }

        // Autre profil (ne devrait plus arriver, My Demon Stats est
        // propre au joueur) : ancien chargement direct.
        Ref<DemonStatsLayer> self = this;
        std::string name = m_username;
        std::thread([self, name, localDemons, ownProfile]() {
            fetchDemonsProgressive(name, localDemons, ownProfile,
                [self](FetchResult const& snapshot, bool done) {
                    Loader::get()->queueInMainThread([self, snapshot, done]() {
                        if (self && self->m_alive) self->showResult(snapshot, !done);
                    });
                });
        }).detach();

        return true;
    }

    void onClearSearch(CCObject*) {
        m_searchQuery.clear();
        m_rankJumpQuery.clear();
        m_rankJumpDone = false;
        m_rankBlinkUntil = 0;
        if (m_searchInput) m_searchInput->setString("", false);
        if (m_clearSearchBtn) m_clearSearchBtn->setVisible(false);
        m_forceScrollTop = true;
        if (m_hasResult) showResult(m_lastResult, m_lastLoading);
    }

    void showResult(FetchResult const& result, bool loading = false) {
        // Memorise le classement complet : la recherche refiltre a
        // partir de lui sans relancer aucun chargement, et le
        // chargement progressif continue de publier ses etapes ici,
        // filtrees par la recherche en cours le cas echeant.
        m_lastResult = result;
        m_lastLoading = loading;
        m_hasResult = true;
        auto win = CCDirector::sharedDirector()->getWinSize();
        // Usual Skill  : spinner tant que le chargement
        // n'est pas termine, car une valeur partielle (tiers du
        // top 5 pas encore tous connus) serait fausse. Valeur
        // decimale top5/5 seulement quand elle est fiable/finale.
        int used = 0;
        double skill = playerSkill(result.demons, used);
        // Liste complete mais tiers encore en arriere-plan  :
        // l'Usual Skill reste en spinner tant qu'un tier non
        // resolu peut encore changer le top 5, sans bloquer la liste.
        bool skillLoading = loading;
        if (!skillLoading) {
            for (auto const& d : result.demons) {
                if (d.levelId > 0 && d.rating <= 0 && d.stars != 0
                    && (!d.tierSearched || d.placement > 0)) {
                    skillLoading = true;
                    break;
                }
            }
        }
        if (skillLoading) {
            m_skillLabel->setString("Usual Skill:");
            m_skillLabel->setPositionX(m_headerRightX - 26.f);
            if (m_skillSpinner) m_skillSpinner->setVisible(true);
        } else {
            char buf[96];
            if (used > 0) {
                std::snprintf(buf, sizeof(buf), "Usual Skill: %.2f", skill);
            } else {
                std::snprintf(buf, sizeof(buf), "Usual Skill: -");
            }
            m_skillLabel->setString(buf);
            m_skillLabel->setPositionX(m_headerRightX);
            if (m_skillSpinner) m_skillSpinner->setVisible(false);
        }

        // Hardest = top 1 du classement, mis a jour a chaque vague
        // des qu'il est connu (nom reel, jamais l'ID). Tant que le
        // top 1 n'est pas connu : "Hardest:" + spinner, pas "..."
        // .
        std::string hardest = loading ? "Hardest:" : "Hardest: -";
        bool hardestKnown = !result.demons.empty();
        if (hardestKnown) {
            std::string topName = sanitizeForFont(result.demons.front().name);
            if (topName.empty()) topName = "Unknown level";
            hardest = "Hardest: " + topName;
        }
        m_hardestLabel->setString(hardest.c_str());
        m_hardestLabel->setPositionX(
            hardestKnown ? m_headerRightX : m_headerRightX - 26.f);
        if (m_hardestSpinner) {
            m_hardestSpinner->setVisible(!hardestKnown && loading);
        }
        float hardestScale = 0.52f;
        if (m_hardestLabel->getContentSize().width * hardestScale
                > m_hardestMaxW) {
            hardestScale = m_hardestMaxW
                / m_hardestLabel->getContentSize().width;
        }
        m_hardestLabel->setScale(hardestScale);

        // En-tete simple demande par the player  : juste le compteur,
        // qui monte progressivement pendant le chargement. Spinner
        // seulement au tout debut, quand aucun demon n'est encore
        // connu et que ca charge  ; compteur final "0"
        // seulement si le chargement est termine sans demon.
        bool statusSpinning = loading && result.demons.empty();
        if (m_statusSpinner) m_statusSpinner->setVisible(statusSpinning);
        std::string status = statusSpinning
            ? std::string()
            : std::to_string(result.demons.size())
                + " demons completed";
        status = sanitizeForFont(status);
        m_statusLabel->setString(status.c_str());
        float maxW = win.width - 40.f;
        m_statusLabel->setScale(0.85f);
        if (m_statusLabel->getContentSize().width * 0.85f > maxW) {
            m_statusLabel->setScale(maxW / m_statusLabel->getContentSize().width);
        }

        // Position de defilement a PRESERVER  :
        // quand la liste grandit pendant le chargement, le contenu
        // s'allonge vers le haut ; sans restauration, la vue glissait
        // toute seule vers le pied de la liste. On memorise l'offset
        // depuis le haut avant de reconstruire, on le restaure apres :
        // si le doigt ne glisse pas, la liste ne defile pas.
        float savedScrollOffset = m_shownOnce
            ? m_scroll->getScrollFromTop() : 0.f;

        // Lignes de la liste
        auto content = m_scroll->m_contentLayer;
        content->removeAllChildren();
        float rowH = 30.f;
        float listW = m_scroll->getContentSize().width;
        // Filtre de recherche  : correspondance partielle,
        // insensible a la casse, sur le nom du niveau. Chaque resultat
        // garde son rang d'origine dans le classement complet, pour
        // trouver rapidement a quel rang se trouve tel niveau. Le
        // compteur, l'Usual Skill et le Hardest restent calcules
        // sur le classement complet, pas sur les resultats filtres.
        std::string query = lower(m_searchQuery);
        size_t qBegin = query.find_first_not_of(" \t");
        size_t qEnd = query.find_last_not_of(" \t");
        query = (qBegin == std::string::npos)
            ? std::string()
            : query.substr(qBegin, qEnd - qBegin + 1);
        // Recherche par rang : "12" ou "#12" (espaces tolérés) =
        // saut direct au rang 12, sans filtrer la liste. Tout le
        // reste (nom, nom avec chiffres) garde la recherche par
        // nom existante. Rang hors limites : aucun saut, aucun
        // crash, la liste complete reste affichee ; si le rang
        // arrive plus tard pendant le chargement progressif, le
        // saut se fera a ce moment-la.
        long rankTarget = -1;
        {
            std::string rq = query;
            if (!rq.empty() && rq.front() == '#') rq.erase(rq.begin());
            size_t rb = rq.find_first_not_of(" \t");
            size_t re = rq.find_last_not_of(" \t");
            rq = (rb == std::string::npos)
                ? std::string() : rq.substr(rb, re - rb + 1);
            bool allDigits = !rq.empty()
                && rq.find_first_not_of("0123456789")
                       == std::string::npos;
            if (allDigits) {
                rankTarget = rq.size() > 6
                    ? 1000000L : std::stol(rq);
            }
        }
        bool rankMode = rankTarget >= 0;
        if (rankMode) {
            if (m_rankJumpQuery != query) {
                // Nouvelle saisie de rang : un saut + clignotement.
                m_rankJumpQuery = query;
                m_rankJumpDone = false;
                using namespace std::chrono;
                m_rankBlinkUntil = duration_cast<duration<double>>(
                    steady_clock::now().time_since_epoch()).count() + 3.5;
            }
        } else {
            m_rankJumpQuery.clear();
            m_rankJumpDone = false;
        }
        // Classement AFFICHE  : le classement reel, plus, si
        // on arrive par un clic sur un rang rouge, le demon non
        // complete insere PROVISOIREMENT a son rang hypothetique,
        // uniquement pour cette visite. result.demons (compteur,
        // Usual Skill, Hardest ci-dessus) reste le classement reel
        // sans lui ; rien n'est ecrit dans g_latestRanking, donc a
        // la visite normale suivante il a disparu.
        std::vector<DemonEntry> shownDemons = result.demons;
        bool provisionalShown = false;
        if (m_highlight.active && m_highlight.hasProvisional
            && !m_highlight.completed) {
            bool alreadyReal = false;
            for (auto const& e : shownDemons) {
                if (e.levelId == m_highlight.levelId) alreadyReal = true;
            }
            if (!alreadyReal) {
                shownDemons.push_back(m_highlight.provisional);
                sortDemons(shownDemons);
                provisionalShown = true;
            }
        }
        std::vector<std::pair<size_t, DemonEntry>> display;
        int highlightDisplayIndex = -1;
        int rankDisplayIndex = -1;
        for (size_t i = 0; i < shownDemons.size(); i++) {
            // Mode rang : liste complete, aucun filtrage, on garde
            // tout le contexte autour du rang vise.
            if (rankMode || query.empty()
                || lower(shownDemons[i].name).find(query)
                       != std::string::npos) {
                if (m_highlight.active
                    && shownDemons[i].levelId == m_highlight.levelId) {
                    highlightDisplayIndex =
                        static_cast<int>(display.size());
                }
                if (rankMode
                    && static_cast<long>(i) + 1 == rankTarget) {
                    rankDisplayIndex =
                        static_cast<int>(display.size());
                }
                display.emplace_back(i, shownDemons[i]);
            }
        }
        // Rang arrive apres coup pendant le chargement : relancer
        // le clignotement au moment ou le saut devient possible.
        if (rankMode && !m_rankJumpDone && rankDisplayIndex >= 0) {
            using namespace std::chrono;
            double now = duration_cast<duration<double>>(
                steady_clock::now().time_since_epoch()).count();
            if (now >= m_rankBlinkUntil) m_rankBlinkUntil = now + 3.5;
        }
        float totalH = std::max(m_scroll->getContentSize().height,
                                rowH * static_cast<float>(display.size()) + 8.f);
        content->setContentSize({listW, totalH});

        // Boutons play  : un seul menu couvrant tout le contenu,
        // touches limitees au rectangle ecran de la liste.
        auto scrollWorld = m_scroll->convertToWorldSpace({0, 0});
        auto playMenu = PlayButtonsMenu::create(CCRect(
            scrollWorld.x, scrollWorld.y,
            m_scroll->getContentSize().width,
            m_scroll->getContentSize().height));
        playMenu->setContentSize({listW, totalH});
        playMenu->setAnchorPoint({0.f, 0.f});
        playMenu->ignoreAnchorPointForPosition(false);
        playMenu->setPosition({0, 0});
        content->addChild(playMenu, 2);

        if (display.empty() && !query.empty() && !loading) {
            auto none = CCLabelBMFont::create("No demons found", "bigFont.fnt");
            none->setScale(0.5f);
            none->setOpacity(180);
            none->setPosition({listW / 2.f, totalH - 28.f});
            content->addChild(none, 1);
        }
        for (size_t i = 0; i < display.size(); i++) {
            auto const& d = display[i].second;
            size_t originalRank = display[i].first;
            float y = totalH - rowH * (static_cast<float>(i) + 0.5f) - 4.f;

            // Fond de ligne alterne, dans la zone de liste uniquement
            auto rowBg = CCLayerColor::create(
                i % 2 == 0 ? ccc4(0, 0, 0, 90) : ccc4(255, 255, 255, 28),
                listW - 8.f, rowH - 3.f);
            rowBg->setPosition({4, y - (rowH - 3.f) / 2});
            content->addChild(rowBg, 0);

            // Clignotement du niveau vise  : voile vert si
            // complete, rouge si provisoire non complete, quelques
            // secondes, sous les textes pour rester lisible.
            if (m_highlight.active && d.levelId == m_highlight.levelId) {
                using namespace std::chrono;
                double now = duration_cast<duration<double>>(
                    steady_clock::now().time_since_epoch()).count();
                if (!m_highlightScrolled) {
                    m_highlightBlinkUntil = now + 3.5;
                }
                if (now < m_highlightBlinkUntil) {
                    bool green = !provisionalShown;
                    auto flash = CCLayerColor::create(
                        green ? ccc4(60, 255, 90, 60)
                              : ccc4(255, 60, 60, 60),
                        listW - 8.f, rowH - 3.f);
                    flash->setPosition({4, y - (rowH - 3.f) / 2});
                    content->addChild(flash, 0);
                    flash->runAction(CCSequence::createWithTwoActions(
                        CCRepeat::create(CCSequence::createWithTwoActions(
                            CCFadeTo::create(0.28f, 175),
                            CCFadeTo::create(0.28f, 45)), 6),
                        CCFadeOut::create(0.3f)));
                }
            }

            // Clignotement du rang vise par la recherche par rang,
            // vert comme le clic sur un rang complete.
            if (rankMode
                && static_cast<long>(originalRank) + 1 == rankTarget) {
                using namespace std::chrono;
                double now = duration_cast<duration<double>>(
                    steady_clock::now().time_since_epoch()).count();
                if (now < m_rankBlinkUntil) {
                    auto flash = CCLayerColor::create(
                        ccc4(60, 255, 90, 60), listW - 8.f, rowH - 3.f);
                    flash->setPosition({4, y - (rowH - 3.f) / 2});
                    content->addChild(flash, 0);
                    flash->runAction(CCSequence::createWithTwoActions(
                        CCRepeat::create(CCSequence::createWithTwoActions(
                            CCFadeTo::create(0.28f, 175),
                            CCFadeTo::create(0.28f, 45)), 6),
                        CCFadeOut::create(0.3f)));
                }
            }

            // Rang dans la liste du joueur
            auto rank = CCLabelBMFont::create(
                ("#" + std::to_string(originalRank + 1)).c_str(), "bigFont.fnt");
            rank->setScale(0.42f);
            rank->setAnchorPoint({0.f, 0.5f});
            rank->setPosition({10, y});
            content->addChild(rank, 1);
            float rankW = rank->getContentSize().width * 0.42f;
            float nameX = std::max(52.f, 10.f + rankW + 8.f);

            // Colonne droite d'abord : placement Demonlist et/ou rating
            // GDDL EXACT avec decimales (demande de the player ), ex.
            // "Tier 4.67". Format anglais : point decimal.
            std::string right;
            if (d.placement > 0) right += "IDL #" + std::to_string(d.placement);
            // Tier affiche AUSSI pour les niveaux Integrated
            // Demonlist, a cote du placement IDL (demande de Romi).
            // Les niveaux unrated ne sont plus dans la liste.
            if (d.rating > 0 && d.stars != 0) {
                if (!right.empty()) right += "  ";
                char rbuf[32];
                std::snprintf(rbuf, sizeof(rbuf), "Tier %.2f", d.rating);
                right += rbuf;
            }
            // Tier encore en chargement : spinner qui tourne a la
            // place du tier, PAS "Unrated" (demande de the player). Unrated
            // seulement quand la recherche est terminee sans tier.
            // spinner tant que l'absence de tier n'est pas
            // PROUVEE, meme chargement termine. Avant, la fin du
            // chargement basculait tout tier non resolu (echec
            // 429/reseau, jamais tente) en "Unrated" : c'etait le
            // bug signale par the player.
            bool showSpinner = d.rating <= 0 && d.stars != 0
                && (!d.tierSearched || d.placement > 0);
            // Plus aucun libelle "Unrated" : les niveaux unrated
            // sont exclus, et un tier absent prouve ne montre rien.
            float spinnerReserve = showSpinner ? 26.f : 0.f;
            // Reserve du bouton play a l'extreme droite de la ligne :
            // le tier et le spinner se placent a sa gauche, le nom est
            // borne en consequence, rien ne se chevauche.
            float playReserve = d.levelId > 0 ? 32.f : 0.f;
            float rightW = spinnerReserve + playReserve;
            if (!right.empty()) {
                auto rightLabel = CCLabelBMFont::create(right.c_str(), "goldFont.fnt");
                float rightScale = 0.5f;
                float rightMaxW = listW * 0.42f - spinnerReserve - playReserve;
                if (rightLabel->getContentSize().width * rightScale > rightMaxW) {
                    rightScale = rightMaxW / rightLabel->getContentSize().width;
                }
                rightLabel->setScale(rightScale);
                rightLabel->setAnchorPoint({1.f, 0.5f});
                rightLabel->setPosition(
                    {listW - 12 - spinnerReserve - playReserve, y});
                content->addChild(rightLabel, 1);
                rightW += rightLabel->getContentSize().width * rightScale;
            }
            if (showSpinner) {
                auto spinner = LoadingSpinner::create(18.f);
                spinner->setPosition({listW - 23 - playReserve, y});
                content->addChild(spinner, 1);
            }

            // Nom, borne selon la vraie largeur de la colonne droite,
            // pour ne jamais la toucher ni sortir de la liste
            std::string name = sanitizeForFont(d.name);
            if (name.empty()) name = "Unknown level"; // jamais l'ID brut
            auto nameLabel = CCLabelBMFont::create(name.c_str(), "bigFont.fnt");
            nameLabel->setAnchorPoint({0.f, 0.5f});
            float nameMaxW = std::max(40.f, listW - nameX - rightW - 12.f);
            float scale = 0.48f;
            if (nameLabel->getContentSize().width * scale > nameMaxW) {
                scale = nameMaxW / nameLabel->getContentSize().width;
            }
            nameLabel->setScale(scale);
            nameLabel->setPosition({nameX, y});
            content->addChild(nameLabel, 1);

            // Petit triangle play a cote du niveau  : tap = page du niveau, pour y jouer.
            if (d.levelId > 0) {
                CCSprite* playSpr = CCSprite::createWithSpriteFrameName(
                    "GJ_playBtn_001.png");
                CCNode* playNode = playSpr;
                if (!playNode) {
                    auto fallback = CCLabelBMFont::create(">", "bigFont.fnt");
                    fallback->setColor({90, 255, 90});
                    playNode = fallback;
                }
                float playH = playNode->getContentSize().height;
                if (playH > 0) playNode->setScale(24.f / playH);
                auto playBtn = CCMenuItemSpriteExtra::create(
                    playNode, this,
                    menu_selector(DemonStatsLayer::onPlayLevel));
                playBtn->setTag(d.levelId);
                playBtn->setUserObject(CCString::create(
                    sanitizeForFont(d.name)));
                playBtn->setPosition({listW - 20, y});
                playMenu->addChild(playBtn);
            }
        }
        // Recentrage pendant le clignotement seulement si la liste
        // est restee exactement ou le clic l'avait mise (doigt pas
        // touche) et que les etapes suivantes ont deplace la ligne.
        bool highlightRecenter = false;
        if (m_highlight.active && m_highlightScrolled
            && highlightDisplayIndex >= 0) {
            using namespace std::chrono;
            double now = duration_cast<duration<double>>(
                steady_clock::now().time_since_epoch()).count();
            highlightRecenter = now < m_highlightBlinkUntil
                && std::abs(m_scroll->getScrollFromTop()
                            - m_highlightScrollOffset) < 2.f;
        }
        if (rankMode && !m_rankJumpDone && rankDisplayIndex >= 0) {
            // Saut de recherche par rang : centrer la ligne du rang
            // vise, une seule fois par saisie. Ensuite la liste
            // reste sous le controle du doigt.
            float centerFromTop =
                4.f + rowH * (rankDisplayIndex + 0.5f);
            float maxOffset = std::max(
                0.f, totalH - m_scroll->getContentSize().height);
            float offset = std::clamp(
                centerFromTop - m_scroll->getContentSize().height / 2.f,
                0.f, maxOffset);
            m_scroll->scrollToFromTop(offset);
            m_rankJumpDone = true;
            m_shownOnce = true;
            m_forceScrollTop = false;
            log::info("My Demon Stats: recherche rang #{}, ligne "
                      "centree a l'index {}",
                      rankTarget, rankDisplayIndex);
        } else if (m_highlight.active
            && (!m_highlightScrolled || highlightRecenter)
            && highlightDisplayIndex >= 0) {
            // Defilement demande par le clic sur le rang : centrer la
            // ligne du niveau dans la liste, une seule fois. Ensuite
            // la liste reste sous le controle du doigt comme avant.
            float centerFromTop =
                4.f + rowH * (highlightDisplayIndex + 0.5f);
            float maxOffset = std::max(
                0.f, totalH - m_scroll->getContentSize().height);
            float offset = std::clamp(
                centerFromTop - m_scroll->getContentSize().height / 2.f,
                0.f, maxOffset);
            m_scroll->scrollToFromTop(offset);
            m_highlightScrollOffset = offset;
            m_highlightScrolled = true;
            m_shownOnce = true;
            m_forceScrollTop = false;
            log::info("My Demon Stats: clic rang, niveau {} montre a "
                      "l'index {} (provisoire={})",
                      m_highlight.levelId, highlightDisplayIndex,
                      provisionalShown);
        } else if (!m_shownOnce || m_forceScrollTop) {
            m_scroll->scrollToTop();
            m_shownOnce = true;
            m_forceScrollTop = false;
        } else {
            // Restauration exacte de la position d'avant reconstruction :
            // le chargement ne fait jamais defiler la liste tout seul,
            // seul le doigt de l'utilisateur la deplace.
            m_scroll->scrollToFromTop(savedScrollOffset);
        }
    }

    // Tap sur le triangle play d'une ligne  : ouvre la page du
    // niveau pour y jouer.
    // - Demons officiels (ids GDDL 1/2/3) : page officielle du niveau
    //   dans le selecteur de niveaux (Clubstep, Theory of Everything 2,
    //   Deadlocked sont les niveaux principaux 14/18/20, pages 13/17/19).
    // - Autres niveaux : niveau sauvegarde local s'il existe, sinon
    //   niveau "stub" avec son ID ; dans les deux cas
    //   GameLevelManager::gotoLevelPage, la meme route que le clic sur
    //   un niveau dans les listes du jeu, qui ouvre LevelInfoLayer et
    //   laisse le jeu telecharger le niveau si besoin.
    void onPlayLevel(CCObject* sender) {
        auto* node = typeinfo_cast<CCNode*>(sender);
        if (!node) return;
        int levelId = node->getTag();
        std::string name;
        if (auto* str = typeinfo_cast<CCString*>(node->getUserObject())) {
            name = str->getCString();
        }
        if (levelId <= 0) return;
        log::info("My Demon Stats: play tap niveau {} ({})", levelId, name);

        if (levelId >= 1 && levelId <= 3) {
            int mainId = (levelId == 1) ? 14 : (levelId == 2) ? 18 : 20;
            auto scene = LevelSelectLayer::scene(mainId - 1);
            if (scene) {
                CCDirector::sharedDirector()->pushScene(
                    CCTransitionFade::create(0.4f, scene));
                return;
            }
        }
        auto* glm = GameLevelManager::sharedState();
        if (!glm) return;
        GJGameLevel* level = glm->getSavedLevel(levelId);
        if (!level) {
            level = GJGameLevel::create();
            if (!level) return;
            level->m_levelID = geode::SeedValueRSV(levelId, 12345);
            level->m_levelName = name.empty() ? "Unknown level" : name;
            level->m_levelType = GJLevelType::Saved;
            level->m_levelNotDownloaded = true;
        }
        glm->gotoLevelPage(level);
    }

    void onBack(CCObject*) {
        if (m_rankingListenerId > 0) {
            removeRankingListener(m_rankingListenerId);
            m_rankingListenerId = 0;
        }
        CCDirector::sharedDirector()->popSceneWithTransition(
            0.4f, PopTransition::kPopTransitionFade);
    }

    void keyBackClicked() override { onBack(nullptr); }

public:
    ~DemonStatsLayer() override { m_alive = false; }
    static DemonStatsLayer* create(std::string username, bool ownProfile,
                                   HighlightTarget highlight = {}) {
        auto ret = new DemonStatsLayer();
        if (ret && ret->init(username, ownProfile, highlight)) {
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
};

// -------------------------------------------------- clic icone demons ----
//  (correction apres test Pixel de bouton invisible dans le
// popup). Cause probable le drapeau n'etait pose que si
// isSpriteFrameName(sender, "GJ_demonIcon_001.png") reconnaissait le
// bouton stat. Or ce bouton contient icone + compteur : son image
// normale n'est pas directement le sprite demon, le test echouait, le
// drapeau n'etait jamais pose, et DemonInfoPopup::init ne voyait rien.
//
// Detection ROBUSTE , plusieurs signaux independants, aucun ne
// depend d'un seul sprite frame :
//   1. ProfilePage::init/loadPageFromUserInfo : on memorise le dernier
//      profil affiche (propre ou non, pseudo, accountID compare aussi
//      a GJAccountManager). Chez un autre joueur, ce signal dit NON.
//   2. ProfilePage::onStatInfo : tout clic stat sur le profil propre
//      arme un signal horodate (le popup DemonInfoPopup lui-meme prouve
//      ensuite que c'etait les demons : les etoiles ouvrent un autre
//      popup). Recherche profonde du sprite demon dans le sender en
//      signal supplementaire + logs, jamais en condition unique.
//   3. Trois points d'entree popup : DemonInfoPopup::init,
//      FLAlertLayer::show (typeinfo DemonInfoPopup, geometrie finale),
//      et re-verification differee apres show. Ajout idempotent.
//   4. Contenu du popup verifie (labels CLASSIC / PLATFORMER) en
//      signal de confirmation journalise.
// Parcours inchange : aucun bouton sur le profil, clic demons, popup
// d'origine, bouton My Demon Stats a cote de OK, les deux decales et
// centres ensemble DANS le cadre, sans cacher les ecritures
// (Weekly/Gauntlet contraints), rien ne depasse. Profil propre only.

struct ProfileContext {
    bool known = false;
    bool own = false;
    std::string username;
    double atSeconds = 0;
};
ProfileContext g_lastProfile;
double g_lastOwnStatClickAt = -1000;
std::string g_lastOwnStatUsername;

double nowSeconds() {
    using namespace std::chrono;
    return duration_cast<duration<double>>(
        steady_clock::now().time_since_epoch()).count();
}

std::string accountUsername() {
    if (auto* am = GJAccountManager::sharedState()) {
        if (!am->m_username.empty()) return am->m_username;
    }
    return "";
}

void rememberProfile(bool own, std::string username, char const* via) {
    if (username.empty() && own) username = accountUsername();
    g_lastProfile.known = true;
    g_lastProfile.own = own;
    g_lastProfile.username = username;
    g_lastProfile.atSeconds = nowSeconds();
    log::info("My Demon Stats: profil memorise via {} own={} user={}",
              via, own, username);
}

// Recherche profonde (sender + image normale + tous descendants) de
// l'icone demons. Signal supplementaire seulement.
bool subtreeHasDemonIcon(CCNode* node, int depth = 0) {
    if (!node || depth > 6) return false;
    static char const* frames[] = {
        "GJ_demonIcon_001.png", "GJ_demonIcon_002.png",
        "difficulty_10_btn_001.png", "GJ_demonBtn_001.png",
    };
    for (auto* f : frames) {
        if (geode::cocos::isSpriteFrameName(node, f)) return true;
    }
    if (auto* item = typeinfo_cast<CCMenuItemSprite*>(node)) {
        if (auto* img = typeinfo_cast<CCNode*>(item->getNormalImage())) {
            if (subtreeHasDemonIcon(img, depth + 1)) return true;
        }
    }
    if (node->getChildren()) {
        for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
            if (subtreeHasDemonIcon(child, depth + 1)) return true;
        }
    }
    return false;
}

void collectLabels(CCNode* node, std::vector<CCLabelBMFont*>& out,
                   int depth = 0) {
    if (!node || depth > 8) return;
    if (auto* label = typeinfo_cast<CCLabelBMFont*>(node)) out.push_back(label);
    if (node->getChildren()) {
        for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
            collectLabels(child, out, depth + 1);
        }
    }
}

// Rectangle monde d'un noeud (coins convertis depuis l'espace parent).
CCRect worldRect(CCNode* node) {
    auto box = node->boundingBox();
    if (auto* parent = node->getParent()) {
        CCPoint a = parent->convertToWorldSpace({box.getMinX(), box.getMinY()});
        CCPoint b = parent->convertToWorldSpace({box.getMaxX(), box.getMaxY()});
        return CCRect(std::min(a.x, b.x), std::min(a.y, b.y),
                      std::abs(b.x - a.x), std::abs(b.y - a.y));
    }
    return box;
}

// Cadre reel du popup : plus grand fond scale9 du mainLayer.
CCRect popupFrameRect(DemonInfoPopup* popup) {
    auto win = CCDirector::sharedDirector()->getWinSize();
    CCRect best(0, 0, 0, 0);
    std::function<void(CCNode*, int)> walk = [&](CCNode* node, int depth) {
        if (!node || depth > 5) return;
        if (typeinfo_cast<CCScale9Sprite*>(node)) {
            auto r = worldRect(node);
            if (r.size.width > 220.f && r.size.width <= win.width + 2.f
                && r.size.height > 140.f && r.size.height <= win.height + 2.f
                && r.size.width * r.size.height > best.size.width * best.size.height) {
                best = r;
            }
        }
        if (node->getChildren()) {
            for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
                walk(child, depth + 1);
            }
        }
    };
    if (popup->m_mainLayer) walk(popup->m_mainLayer, 0);
    if (best.size.width <= 0.f) {
        // Repli : cadre centre prudent, jamais plein ecran.
        float w = std::min(win.width * 0.82f, 440.f);
        float h = std::min(win.height * 0.82f, 280.f);
        best = CCRect((win.width - w) / 2.f, (win.height - h) / 2.f, w, h);
        log::warn("My Demon Stats: fond popup introuvable, cadre de repli {}x{}",
                  w, h);
    }
    return best;
}

class DemonStatsButtonHandler : public CCObject {
public:
    static DemonStatsButtonHandler* get() {
        static auto* instance = []() {
            auto* h = new DemonStatsButtonHandler();
            h->retain();
            return h;
        }();
        return instance;
    }
    void onMyDemonStats(CCObject* sender) {
        std::string username;
        if (auto* node = typeinfo_cast<CCNode*>(sender)) {
            if (auto* str = typeinfo_cast<CCString*>(node->getUserObject())) {
                username = str->getCString();
            }
            // Ferme le popup demons (ancetre DemonInfoPopup)
            for (CCNode* p = node; p; p = p->getParent()) {
                if (auto* popup = typeinfo_cast<DemonInfoPopup*>(p)) {
                    popup->onClose(nullptr);
                    break;
                }
            }
        }
        if (username.empty()) username = accountUsername();
        if (username.empty()) {
            FLAlertLayer::create("My Demon Stats",
                "Profile not loaded yet, try again in a moment.", "OK")->show();
            return;
        }
        auto scene = CCScene::create();
        scene->addChild(DemonStatsLayer::create(username, true));
        CCDirector::sharedDirector()->pushScene(
            CCTransitionFade::create(0.4f, scene));
    }
    // Clic sur le rang a cote du nom  : ouvre My Demon Stats
    // sur l'endroit du niveau dans le classement, ligne clignotante
    // verte (complete) ou rouge (provisoire non complete). Clic
    // seulement quand le rang est connu (spinner avant).
    void onRankTap(CCObject* sender) {
        auto* node = typeinfo_cast<CCNode*>(sender);
        if (!node) return;
        int levelId = node->getTag();
        auto it = g_rankTapInfo.find(levelId);
        if (it == g_rankTapInfo.end() || !it->second.known) return;
        std::string username = accountUsername();
        if (username.empty()) {
            FLAlertLayer::create("My Demon Stats",
                "Profile not loaded yet, try again in a moment.", "OK")->show();
            return;
        }
        HighlightTarget highlight;
        highlight.active = true;
        highlight.levelId = levelId;
        highlight.completed = it->second.completed;
        if (!it->second.completed) {
            highlight.hasProvisional = true;
            highlight.provisional = it->second.entry;
        }
        // Le rang grossit au clic puis revient EXACTEMENT a sa
        // taille normale (m_baseScale synchronise au placement),
        // a chaque clic, sans accumulation.
        if (auto* item = typeinfo_cast<CCMenuItemSpriteExtra*>(node)) {
            float base = item->m_baseScale;
            item->stopAllActions();
            item->runAction(CCSequence::createWithTwoActions(
                CCScaleTo::create(0.08f, base * 1.15f),
                CCScaleTo::create(0.14f, base)));
        }
        log::info("My Demon Stats: clic sur le rang du niveau {} "
                  "(complete={})", levelId, highlight.completed);
        auto scene = CCScene::create();
        scene->addChild(DemonStatsLayer::create(username, true, highlight));
        CCDirector::sharedDirector()->pushScene(
            CCTransitionFade::create(0.4f, scene));
    }
};

// Ajoute (ou re-centre) le bouton dans le popup. Idempotent.
// Retourne true si le bouton est en place dans le cadre.
bool ensureMyDemonStatsButton(DemonInfoPopup* popup, char const* via) {
    if (!popup || !popup->m_buttonMenu) {
        log::warn("My Demon Stats: popup sans buttonMenu via {}", via);
        return false;
    }
    auto* menu = popup->m_buttonMenu;

    // Bouton OK d'origine : ID si present, sinon premier item sprite.
    CCMenuItemSpriteExtra* okBtn = nullptr;
    if (auto* byId = menu->getChildByID("ok-button")) {
        okBtn = typeinfo_cast<CCMenuItemSpriteExtra*>(byId);
    }
    if (!okBtn) okBtn = menu->getChildByType<CCMenuItemSpriteExtra>(0);
    if (!okBtn) {
        log::warn("My Demon Stats: bouton OK introuvable via {}", via);
        return false;
    }

    auto frame = popupFrameRect(popup);
    float frameL = frame.getMinX(), frameR = frame.getMaxX();
    float frameB = frame.getMinY(), frameT = frame.getMaxY();
    float frameCx = (frameL + frameR) / 2.f;

    auto okRect = worldRect(okBtn);
    float okW = okRect.size.width > 0 ? okRect.size.width : 80.f;
    float okH = okRect.size.height > 0 ? okRect.size.height : 34.f;
    float rowY = (okRect.getMinY() + okRect.getMaxY()) / 2.f;
    // La ligne reste a la hauteur du OK d'origine, bornee dans le cadre.
    rowY = std::clamp(rowY, frameB + okH / 2.f + 6.f,
                      frameT - okH / 2.f - 6.f);

    // Ecritures a ne pas cacher a la hauteur de la ligne (Weekly a
    // droite, Gauntlet a gauche) : elles bornent la largeur totale.
    float maxTotalW = frame.size.width - 24.f; // 12 de marge par cote
    std::vector<CCLabelBMFont*> labels;
    if (popup->m_mainLayer) collectLabels(popup->m_mainLayer, labels);
    bool sawClassic = false, sawPlatformer = false;
    for (auto* label : labels) {
        std::string text = label->getString() ? label->getString() : "";
        std::string up = text;
        for (auto& c : up) c = static_cast<char>(std::toupper((unsigned char)c));
        if (up.find("CLASSIC") != std::string::npos) sawClassic = true;
        if (up.find("PLATFORMER") != std::string::npos) sawPlatformer = true;
        if (up.find("WEEKLY") == std::string::npos
            && up.find("GAUNTLET") == std::string::npos) continue;
        auto r = worldRect(label);
        bool verticalOverlap = r.getMinY() < rowY + okH / 2.f
                            && r.getMaxY() > rowY - okH / 2.f;
        if (!verticalOverlap) continue;
        if ((r.getMinX() + r.getMaxX()) / 2.f > frameCx) {
            // Ecriture a droite : le bord droit des boutons reste avant.
            maxTotalW = std::min(maxTotalW,
                                 2.f * std::max(0.f, r.getMinX() - 8.f - frameCx));
        } else {
            maxTotalW = std::min(maxTotalW,
                                 2.f * std::max(0.f, frameCx - r.getMaxX() - 8.f));
        }
    }

    float gap = 12.f;
    float maxMyW = maxTotalW - okW - gap;
    if (maxMyW < 70.f) {
        log::warn("My Demon Stats: pas la place dans le cadre via {} "
                  "(frameW={}, okW={}, maxTotalW={})",
                  via, frame.size.width, okW, maxTotalW);
        return false;
    }

    // Bouton existant (re-centrage) ou creation.
    CCMenuItemSpriteExtra* btn = nullptr;
    if (auto* existing = menu->getChildByID("my-demon-stats-button"_spr)) {
        btn = typeinfo_cast<CCMenuItemSpriteExtra*>(existing);
    }
    if (!btn) {
        auto spr = ButtonSprite::create("My Demon Stats", "bigFont.fnt",
                                        "GJ_button_02.png", 0.62f);
        btn = CCMenuItemSpriteExtra::create(
            spr, DemonStatsButtonHandler::get(),
            menu_selector(DemonStatsButtonHandler::onMyDemonStats));
        btn->setID("my-demon-stats-button"_spr);
        std::string username = !g_lastOwnStatUsername.empty()
            ? g_lastOwnStatUsername : g_lastProfile.username;
        if (username.empty()) username = accountUsername();
        btn->setUserObject(CCString::create(username));
        menu->addChild(btn, 100);
    }

    // Taille maitrisee : hauteur <= OK, largeur <= place disponible.
    // Echelle portee par le bouton entier (visuel + zone tactile).
    float baseW = btn->getContentSize().width;
    float baseH = btn->getContentSize().height;
    if (baseW <= 0.f) baseW = 170.f;
    if (baseH <= 0.f) baseH = okH;
    float scale = std::min({1.f, maxMyW / baseW, okH / baseH});
    btn->setScale(scale);
    btn->m_baseScale = scale; // clic: retour a cette taille, pas a 1
    float myW = baseW * scale;
    float myH = baseH * scale;

    // Les deux boutons decales et centres ensemble dans le cadre :
    // OK a gauche, My Demon Stats a droite, meme Y, rien ne depasse.
    float totalW = okW + gap + myW;
    float leftEdge = frameCx - totalW / 2.f;
    leftEdge = std::clamp(leftEdge, frameL + 12.f, frameR - 12.f - totalW);
    CCPoint okCenter = {leftEdge + okW / 2.f, rowY};
    CCPoint myCenter = {leftEdge + okW + gap + myW / 2.f, rowY};

    // Un layout automatique ecraserait ces positions : on le retire
    // pour ce menu (positions manuelles verifiees ci-dessous).
    if (menu->getLayout()) {
        log::info("My Demon Stats: layout du menu popup retire");
        menu->setLayout(nullptr);
    }
    okBtn->setAnchorPoint({0.5f, 0.5f});
    btn->setAnchorPoint({0.5f, 0.5f});
    okBtn->setPosition(menu->convertToNodeSpace(okCenter));
    btn->setPosition(menu->convertToNodeSpace(myCenter));
    btn->setVisible(true);
    btn->setZOrder(100);

    auto btnRect = worldRect(btn);
    auto okRectAfter = worldRect(okBtn);
    bool inside = btnRect.getMinX() >= frameL - 1.f
               && btnRect.getMaxX() <= frameR + 1.f
               && btnRect.getMinY() >= frameB - 1.f
               && btnRect.getMaxY() <= frameT + 1.f
               && okRectAfter.getMinX() >= frameL - 1.f
               && okRectAfter.getMaxX() <= frameR + 1.f;
    log::info("My Demon Stats: bouton en place via {} classic={} "
              "platformer={} frame=[{:.0f}..{:.0f}]x[{:.0f}..{:.0f}] "
              "ok=[{:.0f}..{:.0f}] my=[{:.0f}..{:.0f}] myH={:.0f} "
              "total={:.0f} inside={}",
              via, sawClassic, sawPlatformer, frameL, frameR, frameB,
              frameT, okRectAfter.getMinX(), okRectAfter.getMaxX(),
              btnRect.getMinX(), btnRect.getMaxX(), myH, totalW, inside);
    return inside;
}

// Decision : ce popup demons est-il celui du profil propre ?
bool shouldAddToPopup(char const* via) {
    double now = nowSeconds();
    bool recentOwnStatClick = (now - g_lastOwnStatClickAt) < 10.0;
    bool lastProfileOwn = g_lastProfile.known && g_lastProfile.own
                       && (now - g_lastProfile.atSeconds) < 180.0;
    bool add = recentOwnStatClick || lastProfileOwn;
    log::info("My Demon Stats: popup demons via {} recentOwnStatClick={} "
              "lastProfileOwn={} -> ajout={}",
              via, recentOwnStatClick, lastProfileOwn, add);
    return add;
}

void tryAddToPopup(DemonInfoPopup* popup, char const* via) {
    if (!popup) return;
    if (!shouldAddToPopup(via)) return;
    ensureMyDemonStatsButton(popup, via);
}

// ------------------------------------------------- menu Play  ----
// Demande de enlever la grosse tuile MY DEMON STATS de la
// premiere rangee du menu Play (Create/Saved/Scores/Quests/Versus
// reprennent leur taille et positions d'origine, rien n'est deplace),
// et mettre a la place une tete de demon classique GD dans l'espace
// libre a droite de la rangee, sous le cadenas, a cote de Versus.
// Correction  ("le bouton est encore grande et de basse
// qualite. Fait qu'il a la meme taille que le cadenas au dessus (et
// bien alignes). Et ameliore la qualite") :
//   - le cadenas reel est mesure a l'ecran (image visible, pas la
//     boite du bouton) et la tete est dimensionnee EXACTEMENT a sa
//     taille (meme largeur, meme hauteur) ;
//   - meme centre X que le cadenas : colonne propre a droite,
//     alignee, sous le cadenas, sans chevaucher Versus, BI ni le
//     bord de l'ecran ;
//   - qualite : tete embarquee en 512x512 (resources/demon-head.png)
//     reduite a la taille du cadenas, donc nette, au lieu du sprite
//     du jeu etire (flou). Repli sur le sprite du jeu si la
//     ressource ne charge pas.
// Clic sur la tete = page My Demon Stats directe. Le parcours profil
// (clic demons, popup, bouton a cote de OK) reste.

void collectMenuItems(CCNode* node, std::vector<CCMenuItemSpriteExtra*>& out,
                      int depth = 0) {
    if (!node || depth > 8) return;
    if (auto* item = typeinfo_cast<CCMenuItemSpriteExtra*>(node)) {
        out.push_back(item);
    }
    if (node->getChildren()) {
        for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
            collectMenuItems(child, out, depth + 1);
        }
    }
}

// Rectangle visible d'un bouton : plus grand sprite descendant
// (l'image reellement dessinee), pas la boite du CCMenuItem qui
// peut contenir des marges. Repli : boite du noeud.
CCRect visibleRect(CCNode* node) {
    CCRect best = worldRect(node);
    float bestArea = 0.f;
    std::function<void(CCNode*, int)> walk = [&](CCNode* n, int depth) {
        if (!n || depth > 6) return;
        if (typeinfo_cast<CCSprite*>(n) && n->isVisible()) {
            auto r = worldRect(n);
            float area = r.size.width * r.size.height;
            if (r.size.width >= 4.f && r.size.height >= 4.f
                && area > bestArea) {
                bestArea = area;
                best = r;
            }
        }
        if (n->getChildren()) {
            for (auto* child : CCArrayExt<CCNode*>(n->getChildren())) {
                walk(child, depth + 1);
            }
        }
    };
    walk(node, 0);
    return best;
}

bool subtreeHasLockIcon(CCNode* node, int depth = 0) {
    if (!node || depth > 6) return false;
    static char const* frames[] = {
        "GJ_lock_001.png", "GJ_lockGray_001.png",
        "GJ_lock_open_001.png", "GJ_lock2_001.png",
        "lock_001.png", "GJ_secretLock_001.png",
    };
    for (auto* f : frames) {
        if (geode::cocos::isSpriteFrameName(node, f)) return true;
    }
    if (auto* item = typeinfo_cast<CCMenuItemSprite*>(node)) {
        if (auto* img = typeinfo_cast<CCNode*>(item->getNormalImage())) {
            if (subtreeHasLockIcon(img, depth + 1)) return true;
        }
    }
    if (node->getChildren()) {
        for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
            if (subtreeHasLockIcon(child, depth + 1)) return true;
        }
    }
    return false;
}

void addMyDemonStatsToCreatorLayer(CCLayer* layer) {
    if (!layer) return;
    if (layer->getChildByIDRecursive("my-demon-stats-creator-button"_spr)) {
        return; // deja ajoute
    }
    auto win = CCDirector::sharedDirector()->getWinSize();

    // Tous les boutons existants : la tete ne doit chevaucher aucun
    // d'eux (Versus, cadenas, BI, etc.). On ne deplace RIEN.
    std::vector<CCMenuItemSpriteExtra*> items;
    collectMenuItems(layer, items);
    std::vector<CCRect> obstacles;
    float topRowCy = win.height * 0.78f; // repli si rangee introuvable
    for (auto* item : items) {
        if (!item || !item->isVisible()) continue;
        auto r = worldRect(item);
        if (r.size.width < 4.f || r.size.height < 4.f) continue;
        obstacles.push_back(r);
        if (r.size.width >= 50.f && r.size.height >= 50.f) {
            float aspect = r.size.width / r.size.height;
            float cy = (r.getMinY() + r.getMaxY()) / 2.f;
            if (aspect >= 0.8f && aspect <= 1.25f && cy > topRowCy) {
                topRowCy = cy;
            }
        }
    }

    // Le cadenas au-dessus : petit bouton en haut a droite. On le
    // reconnait par son sprite si possible, sinon par geometrie
    // (coin haut-droit, petite taille). Sa taille visible reelle
    // devient LA taille de la tete, et son centre X l'alignement.
    CCRect lockRect(0, 0, 0, 0);
    bool lockBySprite = false;
    for (auto* item : items) {
        if (!item || !item->isVisible()) continue;
        auto r = visibleRect(item);
        float cx = (r.getMinX() + r.getMaxX()) / 2.f;
        float cy = (r.getMinY() + r.getMaxY()) / 2.f;
        bool corner = cx >= win.width - 60.f && cy >= win.height - 60.f
                   && r.size.width >= 12.f && r.size.width <= 70.f
                   && r.size.height >= 12.f && r.size.height <= 70.f;
        if (!corner) continue;
        bool sprite = subtreeHasLockIcon(item);
        if (sprite || lockRect.size.width == 0.f) {
            lockRect = r;
            lockBySprite = sprite;
            if (sprite) break;
        }
    }

    // Tete de demon CLASSIQUE D'ORIGINE (precision "quand je
    // parlais d'une bonne qualite, c'est toujours le logo classique
    // mais avec une meilleure qualite. Pas besoin de tout changer") :
    // on utilise le vrai sprite classique du jeu
    // (GJ_demonIcon_001.png, l'icone demons du profil), design
    // inchange, simplement affiche proprement : reduit a la taille
    // du cadenas avec une echelle UNIFORME (bien rond, pas ovale,
    // aucune deformation) et texture antialias, donc net au lieu
    // du gros bouton flou d'avant. La ressource embarquee ne sert
    // que de repli si le sprite du jeu est introuvable.
    CCSprite* head = CCSprite::createWithSpriteFrameName(
        "GJ_demonIcon_001.png");
    bool headFromResource = false;
    if (!head) {
        auto headPath = Mod::get()->getResourcesDir() / "demon-head.png";
        head = CCSprite::create(headPath.string().c_str());
        headFromResource = head != nullptr;
    }
    if (!head) {
        head = CCSprite::createWithSpriteFrameName("diffIcon_06_btn_001.png");
    }
    if (!head) {
        log::warn("My Demon Stats: sprite tete de demon introuvable");
        return;
    }
    if (auto* tex = head->getTexture()) {
        tex->setAntiAliasTexParameters();
    }
    float headW = head->getContentSize().width;
    float headH = head->getContentSize().height;
    if (headW <= 0.f || headH <= 0.f) return;

    auto overlaps = [&](CCRect const& r) {
        for (auto const& o : obstacles) {
            CCRect padded = {o.origin.x - 3.f, o.origin.y - 3.f,
                             o.size.width + 6.f, o.size.height + 6.f};
            if (r.intersectsRect(padded)) return true;
        }
        return false;
    };

    // Meme taille exacte que le cadenas, meme centre X, juste en
    // dessous avec un petit ecart. Si ca chevauchait quelque chose,
    // on descend dans la meme colonne (alignement conserve).
    float targetW = lockRect.size.width > 0.f ? lockRect.size.width : 28.f;
    float targetH = lockRect.size.height > 0.f ? lockRect.size.height : 28.f;
    float cx = lockRect.size.width > 0.f
        ? (lockRect.getMinX() + lockRect.getMaxX()) / 2.f
        : win.width - targetW / 2.f - 8.f;
    float cy = lockRect.size.height > 0.f
        ? lockRect.getMinY() - 10.f - targetH / 2.f
        : topRowCy;
    for (int step = 0; step < 12; ++step) {
        CCRect r = {cx - targetW / 2.f, cy - targetH / 2.f,
                    targetW, targetH};
        bool inside = r.getMinX() >= 2.f && r.getMaxX() <= win.width - 2.f
                   && r.getMinY() >= 2.f && r.getMaxY() <= win.height - 2.f;
        if (inside && !overlaps(r)) break;
        cy -= 6.f; // descend, centre X inchange
    }

    // Tete BIEN RONDE, pas ovale (correction the player) : echelle
    // UNIFORME, proportions d'origine conservees. On ne force pas
    // largeur ET hauteur du cadenas separement (ca etirait la tete
    // en ovale si le cadenas n'est pas carre) : la tete rentre dans
    // la boite du cadenas, taille globale comparable, cercle rond.
    float uniformScale = std::min(targetW / headW, targetH / headH);
    head->setScale(uniformScale);
    targetW = headW * uniformScale;
    targetH = headH * uniformScale;
    auto* btn = CCMenuItemSpriteExtra::create(
        head, DemonStatsButtonHandler::get(),
        menu_selector(DemonStatsButtonHandler::onMyDemonStats));
    btn->setID("my-demon-stats-creator-button"_spr);
    btn->setUserObject(CCString::create(accountUsername()));

    // Menu propre, au-dessus du reste, position en coordonnees ecran :
    // aucun bouton d'origine n'est deplace ni redimensionne.
    auto* menu = CCMenu::create();
    menu->setPosition({0.f, 0.f});
    menu->setID("my-demon-stats-creator-menu"_spr);
    btn->setPosition(ccp(cx, cy));
    menu->addChild(btn);
    layer->addChild(menu, 100);

    auto r = worldRect(head);
    log::info("My Demon Stats: tete de demon menu Play centre=({:.1f},"
              "{:.1f}) taille={:.1f}x{:.1f} rect=[{:.1f}..{:.1f}]x"
              "[{:.1f}..{:.1f}] cadenas=[{:.1f}..{:.1f}]x[{:.1f}.."
              "{:.1f}] tailleCadenas={:.1f}x{:.1f} cadenasParSprite={} "
              "teteRessourceHD={} ecran={:.0f}x{:.0f}",
              cx, cy, targetW, targetH,
              r.getMinX(), r.getMaxX(), r.getMinY(), r.getMaxY(),
              lockRect.getMinX(), lockRect.getMaxX(),
              lockRect.getMinY(), lockRect.getMaxY(),
              lockRect.size.width, lockRect.size.height,
              lockBySprite, headFromResource, win.width, win.height);
}

} // namespace

class $modify(DemonStatsProfile, ProfilePage) {
    bool init(int accountID, bool ownProfile) {
        if (!ProfilePage::init(accountID, ownProfile)) return false;
        bool own = ownProfile || m_ownProfile;
        if (auto* am = GJAccountManager::sharedState()) {
            if (accountID > 0 && am->m_accountID > 0) {
                own = own || accountID == am->m_accountID;
                if (accountID != am->m_accountID) own = false;
            }
        }
        rememberProfile(own, own ? accountUsername() : "", "ProfilePage::init");
        return true;
    }

    void loadPageFromUserInfo(GJUserScore* score) {
        ProfilePage::loadPageFromUserInfo(score);
        bool own = m_ownProfile;
        std::string username;
        if (score) {
            username = score->m_userName;
            if (auto* am = GJAccountManager::sharedState()) {
                if (score->m_accountID > 0 && am->m_accountID > 0) {
                    own = score->m_accountID == am->m_accountID;
                } else if (!username.empty() && !am->m_username.empty()) {
                    own = lower(username) == lower(am->m_username);
                }
            }
        }
        if (username.empty() && m_usernameLabel) {
            username = m_usernameLabel->getString();
        }
        rememberProfile(own, username, "loadPageFromUserInfo");
    }

    void onStatInfo(CCObject* sender) {
        auto* node = typeinfo_cast<CCNode*>(sender);
        bool demonIcon = node && (node->getID() == "demons-icon"
                                  || subtreeHasDemonIcon(node));
        log::info("My Demon Stats: onStatInfo ownProfile={} demonIcon={} "
                  "senderId={} senderTag={}",
                  m_ownProfile, demonIcon,
                  node ? std::string(node->getID()) : std::string("?"),
                  node ? node->getTag() : -1);
        if (m_ownProfile || (g_lastProfile.known && g_lastProfile.own)) {
            // Tout clic stat du profil propre arme le signal : si le
            // popup qui s'ouvre est DemonInfoPopup, c'etait les demons.
            g_lastOwnStatClickAt = nowSeconds();
            g_lastOwnStatUsername = g_lastProfile.username;
            if (g_lastOwnStatUsername.empty()) {
                g_lastOwnStatUsername = accountUsername();
            }
        }
        ProfilePage::onStatInfo(sender); // popup d'origine, inchange
    }
};

class $modify(DemonStatsPopup, DemonInfoPopup) {
    bool init(int easyClassic, int mediumClassic, int hardClassic,
              int insaneClassic, int extremeClassic, int easyPlatformer,
              int mediumPlatformer, int hardPlatformer, int insanePlatformer,
              int extremePlatformer, int weekly, int gauntlet) {
        if (!DemonInfoPopup::init(easyClassic, mediumClassic, hardClassic,
                insaneClassic, extremeClassic, easyPlatformer,
                mediumPlatformer, hardPlatformer, insanePlatformer,
                extremePlatformer, weekly, gauntlet)) {
            return false;
        }
        tryAddToPopup(this, "DemonInfoPopup::init");
        return true;
    }
};

// Repli principal : FLAlertLayer::show est appele pour tout popup,
// apres init, geometrie finale. Si c'est un DemonInfoPopup du profil
// propre, le bouton est ajoute/re-centre ici, puis re-verifie au
// tour suivant (layout/animation d'ouverture).
class $modify(DemonStatsAlert, FLAlertLayer) {
    void show() {
        FLAlertLayer::show();
        auto* popup = typeinfo_cast<DemonInfoPopup*>(this);
        if (!popup) return;
        tryAddToPopup(popup, "FLAlertLayer::show");
        Ref<DemonInfoPopup> ref = popup;
        Loader::get()->queueInMainThread([ref]() {
            if (ref && ref->getParent()) {
                tryAddToPopup(ref.data(), "recheck-after-show");
            }
        });
    }
};

class $modify(DemonStatsCreator, CreatorLayer) {
    bool init() {
        if (!CreatorLayer::init()) return false;
        addMyDemonStatsToCreatorLayer(this);
        return true;
    }
};

// --------------------------------------- rang sur la page du niveau ----
// Demandes de the player :
// - Page d'un niveau demon deja complete : rang reel dans le
//   classement My Demon Stats a cote du nom, en VERT (correction the player ).
// - Page d'un niveau demon NON complete  : rang
//   HYPOTHETIQUE si le joueur le finissait, calcule par insertion
//   du niveau dans le classement actuel (meme tri que la page :
//   Integrated Demonlist au-dessus par placement, autres par rating
//   GDDL decroissant avec decimales), affiche en ROUGE a cote du
//   nom. Si le niveau se revele etre deja dans le classement
//   (submission GDDL/record en ligne), le rang reel vert remplace
//   le rouge. Tier ET placement introuvables : rien afficher,
//   jamais de rang invente.
// Attention : le rang ne doit JAMAIS cacher le nom. Place apres le
// nom avec un ecart, reduit si le nom est long, ou de l'autre cote
// s'il y a la place la ; jamais par-dessus le nom ni les autres
// ecritures. Classement precharge des l'entree dans le jeu
// reutilise ; mise a jour des que les donnees arrivent, sans
// bloquer la page.


struct RankWaiter {
    int levelId = 0;
    Ref<CCLabelBMFont> rankLabel;
    Ref<CCMenuItemSpriteExtra> rankItem; // rang cliquable 
    Ref<LoadingSpinner> rankSpinner; // rang en chargement 
    Ref<CCLabelBMFont> titleLabel;
    bool hypothetical = false;   // demon non complete : rang rouge
    DemonEntry candidate;        // le niveau a inserer (si hypothetique)
    bool candidateKnown = false; // placement ou rating connu
    bool candidateFetchDone = false;
};
std::vector<RankWaiter> g_rankWaiters; // thread principal seulement

// Bug corrige (retour Romi) : CCMenuItemSpriteExtra anime le clic
// vers m_baseScale * m_scaleMultiplier puis revient a m_baseScale,
// capture a la creation (= 1). Or le rang est affiche reduit via
// setScale(scale) : apres un clic il revenait donc a l'echelle 1,
// beaucoup plus grand, jamais a sa taille normale. On synchronise
// m_baseScale avec l'echelle reelle a chaque placement.
void setRankScale(CCNode* node, float scale) {
    node->setScale(scale);
    if (auto* item = typeinfo_cast<CCMenuItemSpriteExtra*>(node)) {
        item->m_baseScale = scale;
    }
}

void positionRankLabel(CCNode* rankLabel, CCLabelBMFont* titleLabel) {
    if (!rankLabel || !titleLabel || !rankLabel->getParent()) return;
    auto win = CCDirector::sharedDirector()->getWinSize();
    auto titleRect = worldRect(titleLabel);
    float titleCy = (titleRect.getMinY() + titleRect.getMaxY()) / 2.f;
    // Hauteur maitrisee : un peu plus petite que le nom.
    float baseH = rankLabel->getContentSize().height;
    float baseW = rankLabel->getContentSize().width;
    if (baseH <= 0.f || baseW <= 0.f) return;
    float scale = std::min(titleRect.size.height * 0.8f, 24.f) / baseH;
    float rankW = baseW * scale;
    float gap = 8.f;
    float spaceRight = win.width - 8.f - (titleRect.getMaxX() + gap);
    float spaceLeft = titleRect.getMinX() - gap - 8.f;
    float x = 0.f;
    bool anchorLeft = true;
    if (rankW <= spaceRight) {
        x = titleRect.getMaxX() + gap; // apres le nom, ecart garanti
    } else if (rankW <= spaceLeft) {
        x = titleRect.getMinX() - gap; // avant le nom, ecart garanti
        anchorLeft = false;
    } else if (spaceRight >= spaceLeft && spaceRight > 18.f) {
        scale *= spaceRight / rankW;   // nom long : rang reduit
        rankW = baseW * scale;
        x = titleRect.getMaxX() + gap;
    } else if (spaceLeft > 18.f) {
        scale *= spaceLeft / rankW;
        rankW = baseW * scale;
        x = titleRect.getMinX() - gap;
        anchorLeft = false;
    } else {
        // Aucune place a cote sans cacher le nom : juste sous le nom,
        // aligne a droite du nom, sans recouvrir le nom lui-meme.
        rankLabel->setAnchorPoint({1.f, 1.f});
        setRankScale(rankLabel, scale);
        CCPoint world = {titleRect.getMaxX(), titleRect.getMinY() - 2.f};
        rankLabel->setPosition(
            rankLabel->getParent()->convertToNodeSpace(world));
        return;
    }
    rankLabel->setAnchorPoint(anchorLeft ? CCPoint{0.f, 0.5f}
                                         : CCPoint{1.f, 0.5f});
    setRankScale(rankLabel, scale);
    CCPoint world = {x, titleCy};
    rankLabel->setPosition(
        rankLabel->getParent()->convertToNodeSpace(world));
}

// Rang hypothetique : insertion du candidat dans le classement
// actuel avec EXACTEMENT le meme tri que la page My Demon Stats
// (sortDemons : Demonlist par placement d'abord, puis rating GDDL
// decroissant, decimales comprises). Renvoie 0 si le candidat est
// deja dans le classement (rang reel alors) ou inconnu.
int hypotheticalRank(DemonEntry const& candidate) {
    if (candidate.stars == 0 && candidate.placement <= 0) return 0;
    for (auto const& e : g_latestRanking) {
        if (e.levelId == candidate.levelId) return 0;
    }
    auto merged = g_latestRanking;
    merged.push_back(candidate);
    sortDemons(merged);
    for (size_t i = 0; i < merged.size(); ++i) {
        if (merged[i].levelId == candidate.levelId) {
            return static_cast<int>(i) + 1;
        }
    }
    return 0;
}

// Rafraichit tous les rangs affiches sur les pages de niveaux
// ouvertes ; oublie les pages fermees et les rangs definitifs.
// Thread principal seulement.
void refreshRankWaiters() {
    std::vector<RankWaiter> alive;
    for (auto& w : g_rankWaiters) {
        if (!w.rankLabel || !w.rankItem || !w.rankItem->getParent()
            || !w.titleLabel || !w.titleLabel->getParent()) {
            continue; // page fermee : on oublie
        }
        int actualRank = 0;
        for (size_t i = 0; i < g_latestRanking.size(); ++i) {
            if (g_latestRanking[i].levelId == w.levelId) {
                actualRank = static_cast<int>(i) + 1;
                break;
            }
        }
        if (actualRank > 0) {
            // Demon deja dans le classement : rang reel, vert, clic
            // autorise vers sa place dans le classement .
            if (w.rankSpinner) w.rankSpinner->setVisible(false);
            w.rankLabel->setColor({80, 255, 80});
            w.rankLabel->setString(
                ("#" + std::to_string(actualRank)).c_str());
            w.rankItem->setContentSize(w.rankLabel->getContentSize());
            w.rankLabel->setPosition(
                {w.rankItem->getContentSize().width / 2.f,
                 w.rankItem->getContentSize().height / 2.f});
            w.rankLabel->setVisible(true);
            w.rankItem->setVisible(true);
            positionRankLabel(w.rankItem.data(), w.titleLabel.data());
            RankTapInfo info;
            info.known = true;
            info.completed = true;
            info.entry = g_latestRanking[actualRank - 1];
            g_rankTapInfo[w.levelId] = info;
        } else if (w.hypothetical && w.candidateKnown
                   && (g_rankingDone || !g_latestRanking.empty())) {
            // Pas de faux "#1" pendant que le classement precharge
            // n'a encore rien publie : on attend la premiere vague.
            // Demon non complete : rang si on le finissait, rouge.
            int hypo = hypotheticalRank(w.candidate);
            if (hypo > 0) {
                if (w.rankSpinner) w.rankSpinner->setVisible(false);
                w.rankLabel->setColor({255, 70, 70});
                w.rankLabel->setString(
                    ("#" + std::to_string(hypo)).c_str());
                w.rankItem->setContentSize(
                    w.rankLabel->getContentSize());
                w.rankLabel->setPosition(
                    {w.rankItem->getContentSize().width / 2.f,
                     w.rankItem->getContentSize().height / 2.f});
                w.rankLabel->setVisible(true);
                w.rankItem->setVisible(true);
                positionRankLabel(w.rankItem.data(),
                                  w.titleLabel.data());
                // Clic autorise : visite provisoire rouge .
                RankTapInfo info;
                info.known = true;
                info.completed = false;
                info.entry = w.candidate;
                g_rankTapInfo[w.levelId] = info;
            } else {
                w.rankItem->setVisible(false);
                if (w.rankSpinner) w.rankSpinner->setVisible(false);
                g_rankTapInfo[w.levelId].known = false;
            }
        } else {
            // Rang pas encore connu : petit spinner qui tourne a
            // cote du nom tant que ca charge , jamais de rang invente. Recherche terminee
            // sans rang : rien afficher, spinner compris.
            w.rankItem->setVisible(false);
            g_rankTapInfo[w.levelId].known = false;
            bool stillLoading = !g_rankingDone
                || (w.hypothetical && !w.candidateFetchDone);
            if (w.rankSpinner) {
                w.rankSpinner->setVisible(stillLoading);
                if (stillLoading) {
                    positionRankLabel(w.rankSpinner.data(),
                                      w.titleLabel.data());
                }
            }
        }
        bool keep = !g_rankingDone
            || (w.hypothetical && !w.candidateFetchDone
                && actualRank == 0);
        if (keep) alive.push_back(w);
    }
    g_rankWaiters = alive;
}

int g_unratedRetryRounds = 0;
bool g_unratedRetryRunning = false;

// Reessais en arriere-plan des tiers non resolus  : si des
// tiers ont echoue (429/reseau) malgre les reessais et le balayage
// final, ils restent en spinner (jamais Unrated a tort) et sont
// re-cherches apres une pause, classement mis a jour en direct
// (page ouverte comprise, via les listeners). Au plus 6 passages
// espaces, pour laisser la limite GDDL (100 req/min) se rouvrir.
void scheduleUnratedRetry() {
    if (g_unratedRetryRunning || g_unratedRetryRounds >= 6) return;
    std::vector<int> unresolved;
    std::map<int, bool> unresolvedDemonlist;
    for (auto const& e : g_latestRanking) {
        if (e.levelId > 0 && e.rating <= 0 && e.stars != 0
            && (!e.tierSearched || e.placement > 0)) {
            unresolved.push_back(e.levelId);
            unresolvedDemonlist[e.levelId] = e.placement > 0;
        }
    }
    if (unresolved.empty()) return;
    g_unratedRetryRunning = true;
    g_unratedRetryRounds++;
    int round = g_unratedRetryRounds;
    log::info("My Demon Stats: reessai arriere-plan {} pour {} "
              "tiers non resolus", round, unresolved.size());
    std::thread([unresolved, unresolvedDemonlist, round]() {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(4000 * round));
        std::map<int, GddlLevelResult> results;
        for (size_t base = 0; base < unresolved.size(); base += 8) {
            size_t count = std::min<size_t>(8, unresolved.size() - base);
            std::vector<std::thread> workers;
            std::mutex resultsMutex;
            for (size_t i = 0; i < count; i++) {
                int levelId = unresolved[base + i];
                workers.emplace_back([&, levelId]() {
                    auto res = fetchGddlLevel(levelId,
                        unresolvedDemonlist.count(levelId)
                            && unresolvedDemonlist.at(levelId));
                    std::lock_guard<std::mutex> lock(resultsMutex);
                    results[levelId] = res;
                });
            }
            for (auto& t : workers) t.join();
        }
        Loader::get()->queueInMainThread([results]() {
            g_unratedRetryRunning = false;
            bool changed = false;
            for (auto& e : g_latestRanking) {
                auto it = results.find(e.levelId);
                if (it == results.end()) continue;
                if (it->second.rating > 0) {
                    e.rating = it->second.rating;
                    e.tierSearched = true;
                    changed = true;
                } else if (it->second.definitive) {
                    e.tierSearched = true; // absence prouvee
                    changed = true;
                }
                if (e.name.empty() && !it->second.name.empty()) {
                    e.name = it->second.name;
                    changed = true;
                }
            }
            if (changed) {
                sortDemons(g_latestRanking);
                g_rankCache.clear();
                for (size_t i = 0; i < g_latestRanking.size(); ++i) {
                    if (g_latestRanking[i].levelId > 0) {
                        g_rankCache[g_latestRanking[i].levelId] =
                            static_cast<int>(i) + 1;
                    }
                }
                refreshRankWaiters();
                auto listeners = g_rankingListeners;
                for (auto const& entry : listeners) {
                    entry.callback(g_latestRanking, true);
                }
            }
            scheduleUnratedRetry();
        });
    }).detach();
}

void updateRankWaiters(std::vector<DemonEntry> const& demons, bool done) {
    // Thread principal seulement (appele via queueInMainThread).
    g_latestRanking = demons;
    if (done) {
        g_rankingDone = true;
        g_rankFetchRunning = false;
        g_rankCache.clear();
        for (size_t i = 0; i < demons.size(); ++i) {
            if (demons[i].levelId > 0) {
                g_rankCache[demons[i].levelId] =
                    static_cast<int>(i) + 1;
            }
        }
    }
    refreshRankWaiters();
    // Page My Demon Stats ouverte pendant le prechargement : elle
    // recoit chaque etape deja chargee, le reste suit progressivement.
    auto listeners = g_rankingListeners;
    for (auto const& entry : listeners) {
        entry.callback(g_latestRanking, done);
    }
    // Tiers encore non resolus a la fin : reessai en arriere-plan,
    // spinner en attendant, jamais Unrated a tort .
    if (done) scheduleUnratedRetry();
}

void ensureRankFetch() {
    if (g_rankFetchRunning || g_rankingDone) return;
    loadPersistentCache();
    g_rankFetchRunning = true;
    auto localDemons = collectLocalDemons();
    std::string username = accountUsername();
    std::thread([localDemons, username]() {
        fetchDemonsProgressive(username, localDemons, true,
            [](FetchResult const& result, bool done) {
                auto demons = result.demons;
                Loader::get()->queueInMainThread([demons, done]() {
                    updateRankWaiters(demons, done);
                });
            });
    }).detach();
}

// Remplit le candidat depuis les caches de session (prechargement).
// Connu seulement si placement Demonlist connu, ou rating connu
// ET liste Demonlist deja chargee (sinon le niveau pourrait etre
// un Demonlist, ce qui changerait tout le rang).
bool fillCandidateFromCache(DemonEntry& candidate) {
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    auto li = g_listInfoCache.find(candidate.levelId);
    if (li != g_listInfoCache.end() && li->second.placement > 0) {
        candidate.placement = li->second.placement;
        candidate.difficultyRank = 5;
        candidate.stars = 10; // placement IDL = demon rated
        if (candidate.name.empty()) candidate.name = li->second.name;
        // CAUSE du bug signale par Romi : le placement en cache
        // marquait le candidat "connu/termine" avant toute recherche
        // du tier GDDL, donc la ligne provisoire affichait le rang
        // sans tier. Le rang est connu, mais le tier doit encore
        // etre cherche et affiche a cote du placement IDL : on ne
        // retourne true que s'il est la.
        auto ri = g_ratingCache.find(candidate.levelId);
        if (ri != g_ratingCache.end() && ri->second > 0
            && candidate.stars != 0) {
            candidate.rating = ri->second;
            candidate.tierSearched = true;
            return true;
        }
        return false; // tier encore a chercher
    }
    auto ri = g_ratingCache.find(candidate.levelId);
    if (ri != g_ratingCache.end() && ri->second > 0) {
        candidate.rating = ri->second;
        candidate.tierSearched = true;
        return g_demonlistListLoaded
            || !g_listInfoCache.empty();
    }
    return false;
}

// Recupere placement Demonlist / tier GDDL du niveau non complete,
// en arriere-plan, sans bloquer la page. A la fin : rang rouge
// affiche si connu, rien si tier et placement introuvables.
void ensureCandidateFetch(int levelId) {
    std::thread([levelId]() {
        loadPersistentCache();
        DemonEntry candidate;
        candidate.levelId = levelId;
        bool listLoaded = false;
        {
            std::lock_guard<std::mutex> lock(g_cacheMutex);
            listLoaded = g_demonlistListLoaded
                || !g_listInfoCache.empty();
        }
        if (!listLoaded) {
            fetchIntegratedDemonlist();
        }
        bool known = fillCandidateFromCache(candidate);
        // Tier du candidat  : cherche meme si le placement
        // Demonlist est deja connu (sinon la ligne provisoire rouge
        // n'avait pas de tier), avec reessais 429/reseau via
        // fetchGddlLevel. Rang connu si placement OU rating prouve.
        if (candidate.stars == 0) {
            candidate.rating = 0;
            candidate.tierSearched = true; // non rated : pas de tier
        } else if (candidate.rating <= 0) {
            auto res = fetchGddlLevel(levelId, candidate.placement > 0);
            if (res.rating > 0) {
                candidate.rating = res.rating;
                candidate.tierSearched = true;
                known = true;
            } else if (res.definitive) {
                candidate.tierSearched = true; // absence prouvee
            }
            if (candidate.name.empty()) candidate.name = res.name;
            if (res.difficultyRank > candidate.difficultyRank) {
                candidate.difficultyRank = res.difficultyRank;
            }
        }
        if (candidate.placement > 0) known = true;
        log::info("My Demon Stats: rang hypothetique niveau {} : "
                  "placement {}, rating {:.2f}, connu {}",
                  levelId, candidate.placement, candidate.rating,
                  known);
        Loader::get()->queueInMainThread([candidate, known]() {
            for (auto& w : g_rankWaiters) {
                if (w.levelId != candidate.levelId
                    || !w.hypothetical || w.candidateFetchDone) {
                    continue;
                }
                if (candidate.placement > 0) {
                    w.candidate.placement = candidate.placement;
                    w.candidate.difficultyRank = 5;
                }
                if (candidate.rating > 0) {
                    w.candidate.rating = candidate.rating;
                    w.candidate.tierSearched = true;
                } else if (candidate.tierSearched) {
                    // Absence de tier prouvee : la ligne provisoire
                    // peut afficher Unrated, ce n'est pas un echec.
                    w.candidate.tierSearched = true;
                }
                if (w.candidate.name.empty()) {
                    w.candidate.name = candidate.name;
                }
                if (candidate.difficultyRank
                    > w.candidate.difficultyRank) {
                    w.candidate.difficultyRank =
                        candidate.difficultyRank;
                }
                w.candidateKnown = known
                    || w.candidate.placement > 0
                    || w.candidate.rating > 0;
                w.candidateFetchDone = true;
            }
            refreshRankWaiters();
        });
    }).detach();
}

class $modify(DemonStatsLevelInfo, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (!level) return true;
        int rawId = level->m_levelID.value();
        // Officiels : Clubstep 14, ToE2 18, Deadlocked 20 -> ids 1/2/3
        int levelId = (rawId == 14) ? 1 : (rawId == 18) ? 2
                    : (rawId == 20) ? 3 : rawId;
        if (levelId <= 0) return true;
        bool official = (rawId == 14 || rawId == 18 || rawId == 20);
        bool isDemon = level->m_demon.value() > 0 || official;
        if (!isDemon) return true;
        // Niveau unrated (0 stars) : aucun rang, aucun provisoire,
        // il n'existe pas dans My Demon Stats (demande de Romi).
        if (!official && level->m_stars.value() <= 0) return true;
        // Demon deja complete ? Meme detection locale que la page
        // My Demon Stats. Sinon : rang hypothetique rouge .
        bool completedDemon = false;
        for (auto const& e : collectLocalDemons()) {
            if (e.levelId == levelId) { completedDemon = true; break; }
        }
        bool hypothetical = !completedDemon;

        // Label du nom du niveau : texte egal au nom, en haut de la
        // page. Le rang ira a cote, jamais par-dessus.
        auto win = CCDirector::sharedDirector()->getWinSize();
        std::vector<CCLabelBMFont*> labels;
        collectLabels(this, labels);
        std::string want = lower(sanitizeForFont(level->m_levelName));
        CCLabelBMFont* titleLabel = nullptr;
        float bestScore = -1.f;
        for (auto* label : labels) {
            if (!label || !label->isVisible()) continue;
            if (lower(sanitizeForFont(label->getString())) != want) continue;
            auto r = worldRect(label);
            if (r.getMaxY() < win.height * 0.5f) continue;
            float score = r.getMaxY() + r.size.width;
            if (score > bestScore) {
                bestScore = score;
                titleLabel = label;
            }
        }
        if (!titleLabel || !titleLabel->getParent()) {
            log::warn("My Demon Stats: nom du niveau introuvable sur "
                      "LevelInfoLayer, rang non affiche");
            return true;
        }

        auto* rankLabel = CCLabelBMFont::create("#0", "goldFont.fnt");
        rankLabel->setID("my-demon-stats-rank"_spr);
        rankLabel->setColor(hypothetical
            ? ccColor3B{255, 70, 70} : ccColor3B{80, 255, 80});
        rankLabel->setAnchorPoint({0.5f, 0.5f});
        // Rang cliquable  : le label vit dans un bouton menu ;
        // clic seulement quand le rang est connu (bouton invisible et
        // spinner a la place tant que ca charge).
        auto* rankItem = CCMenuItemSpriteExtra::create(
            rankLabel, DemonStatsButtonHandler::get(),
            menu_selector(DemonStatsButtonHandler::onRankTap));
        rankItem->setID("my-demon-stats-rank-button"_spr);
        rankItem->setTag(levelId);
        rankItem->setVisible(false);
        auto* rankMenu = CCMenu::create();
        rankMenu->setPosition({0, 0});
        rankMenu->addChild(rankItem);
        titleLabel->getParent()->addChild(rankMenu, 100);
        // Spinner a la place du rang tant qu'il charge  :
        // meme placement prudent a cote du nom, sans le cacher.
        auto* rankSpinner = LoadingSpinner::create(16.f);
        rankSpinner->setID("my-demon-stats-rank-spinner"_spr);
        titleLabel->getParent()->addChild(rankSpinner, 100);

        RankWaiter waiter;
        waiter.levelId = levelId;
        waiter.rankLabel = rankLabel;
        waiter.rankItem = rankItem;
        waiter.rankSpinner = rankSpinner;
        waiter.titleLabel = titleLabel;
        waiter.hypothetical = hypothetical;
        if (hypothetical) {
            waiter.candidate.levelId = levelId;
            waiter.candidate.name = level->m_levelName;
            waiter.candidate.stars = official ? 10
                                             : level->m_stars.value();
            waiter.candidate.difficultyRank = official
                ? 1 : difficultyRankFromGDValue(level->m_demonDifficulty);
            if (official) {
                // Ratings GDDL connus des officiels (verifies)
                waiter.candidate.rating = (levelId == 1) ? 2.84
                    : (levelId == 2) ? 3.06 : 4.67;
                waiter.candidate.tierSearched = true;
                waiter.candidateKnown = true;
                waiter.candidateFetchDone = true;
            } else {
                waiter.candidateKnown =
                    fillCandidateFromCache(waiter.candidate);
                // Placement connu mais tier pas encore : le rang peut
                // s'afficher, mais la recherche du tier continue.
                waiter.candidateFetchDone = waiter.candidateKnown
                    && waiter.candidate.rating > 0;
                if (waiter.candidate.placement > 0)
                    waiter.candidateKnown = true;
            }
        } else {
            waiter.candidateFetchDone = true;
        }
        g_rankWaiters.push_back(waiter);
        refreshRankWaiters();
        ensureRankFetch();
        if (hypothetical && !waiter.candidateFetchDone) {
            ensureCandidateFetch(levelId);
        }
        log::info("My Demon Stats: rang {} demande pour le niveau {}",
                  hypothetical ? "hypothetique (rouge)" : "reel (vert)",
                  levelId);
        return true;
    }
};

// ------------------------------------------ prechargement au lancement ----
// Precision de the player  : "ca ne doit pas precharger tous les
// niveaux avant que le jeu s'ouvre. Il faut juste que tous les
// niveaux demons completes se chargent progressivement dans les
// demon stats meme si on n'y a pas encore visite. Comme ca, plus
// besoin de charger quand on visitera, du moins, s'il y a beaucoup,
// une grande partie aurait deja ete charge."
// Donc : le jeu s'ouvre normalement d'abord (premier MenuLayer,
// aucun travail bloquant dans init), puis apres un court delai le
// classement se charge PROGRESSIVEMENT en arriere-plan, etape par
// etape plus difficiles d'abord, sur thread secondaire, meme si la
// page My Demon Stats n'est jamais visitee. Placements Demonlist,
// tiers GDDL, noms et rangs remplissent les caches ; quand on
// visite la page ensuite, tout ou une grande partie est deja
// charge et s'affiche immediatement, le reste suit par le listener.

class $modify(DemonStatsPreload, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        static bool preloaded = false;
        if (!preloaded) {
            preloaded = true;
            // Rien de bloquant ici : un thread dort ~0,3 s (le menu
            // est affiche et utilisable), puis demande le demarrage
            // du chargement progressif sur le thread principal. Si
            // l'utilisateur ouvre My Demon Stats avant, la page
            // demarre le meme chargement elle-meme (garde anti-doublon
            // dans ensureRankFetch) et ce delai devient sans effet.
            std::thread([]() {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(300));
                Loader::get()->queueInMainThread([]() {
                    log::info("My Demon Stats: prechargement progressif "
                              "en arriere-plan (jeu deja ouvert)");
                    ensureRankFetch();
                });
            }).detach();
        }
        return true;
    }
};

$on_mod(Loaded) {
    log::info("My Demon Stats par XZeylor Games charge");
}
