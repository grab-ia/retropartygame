/* =========================================================================
 * DreamCastagne — Pre-Game Briefing Guides ("Comment Jouer")
 * Included directly by src/core/game.c (zero contract changes in *.h).
 * ========================================================================= */

typedef struct mg_guide_t {
    const char *id;
    const char *category;
    const char *goal_l1;
    const char *goal_l2;
    const char *tip;
    const char *ctrl_stick; /* NULL if unused */
    const char *ctrl_a;     /* NULL if unused */
    const char *ctrl_b;     /* NULL if unused */
} mg_guide_t;

static const mg_guide_t g_mg_guides[] = {
    {
        "arena_brawl", "COMBAT",
        "EJECTEZ VOS RIVAUX HORS DE L'ARENE !",
        "LA PLATEFORME RETRECIT PEU A PEU.",
        "DERNIER SURVIVANT + BONUS K.O. GAGNENT.",
        "BOUGER", "DASH CHOC", "ONDE CHOC"
    },
    {
        "hyper_slalom", "COURSE",
        "FONCEZ JUSQU'A LA LIGNE D'ARRIVEE !",
        "EVITEZ LES OBSTACLES, PRENEZ LES BOOSTS.",
        "LES BOOSTS RECHARGENT VOTRE TURBO.",
        "DIRIGER", "SAUTER", "TURBO"
    },
    {
        "star_rush", "COLLECTE",
        "RAMASSEZ UN MAXIMUM D'ETOILES D'OR !",
        "EVITEZ LES METEORES QUI TOMBENT.",
        "TACLEZ UN RIVAL POUR LUI VOLER DES PTS.",
        "COURIR", "DASH/TACLE", NULL
    },
    {
        "space_duel", "REFLEXES",
        "ATTENDEZ LE SIGNAL PUIS DEGAINEZ VITE !",
        "NOYAU VERT = [A]  |  NOYAU ROSE = [B].",
        "FAUX DEPART AVANT LE SIGNAL = ETOURDI !",
        NULL, "FEU VERT", "FEU ROSE"
    },
    {
        "bomb_tag", "SURVIE",
        "PASSEZ LA BOMBE AVANT L'EXPLOSION !",
        "TOUCHEZ UN RIVAL POUR LUI TRANSMETTRE.",
        "LE PORTEUR AU ZERO DU CHRONO EXPLOSE.",
        "COURIR", "DASH/PASS", NULL
    },
    {
        "color_floor", "SURVIE",
        "COUREZ SUR LA COULEUR ANNONCEE EN HAUT !",
        "LES AUTRES DALLES TOMBENT DANS LE VIDE.",
        "POUSSEZ LES RIVAUX HORS DE LA BONNE CASE.",
        "COURIR", "DASH/POUS", NULL
    },
    {
        "king_hill", "COMBAT",
        "RESTEZ DANS LA ZONE DOREE POUR SCORER !",
        "SEUL DANS LA ZONE = POINTS DOUBLES (x2).",
        "LA ZONE SE DEPLACE REGULIEREMENT.",
        "BOUGER", "DASH", "ONDE CHOC"
    },
    {
        "laser_sweep", "SURVIE",
        "SAUTEZ PAR-DESSUS LES LASERS ROTATIFS !",
        "LA VITESSE ACCELERE A CHAQUE VAGUE.",
        "BOUSCULEZ VOS RIVAUX AVEC LE DASH.",
        "BOUGER", "SAUTER", "DASH"
    },
    {
        "ice_drift", "COLLECTE",
        "GLISSEZ SUR LA GLACE ET PRENEZ L'OR !",
        "SAUTEZ PAR-DESSUS LES ORBES PLASMA.",
        "ATTENTION A L'INERTIE PRES DU BORD !",
        "GLISSER", "DASH", "SAUTER"
    },
    {
        "cyber_dodge", "SURVIE",
        "ESQUIVEZ LES ORBES PLASMA RICOCHEURS !",
        "ACTIVEZ LE BOUCLIER AU BON MOMENT.",
        "RENVOYER UN ORBE DONNE UN BONUS SCORE.",
        "BOUGER", "BOUCLIER", "DASH"
    },
    {
        "hex_drop", "SURVIE",
        "CHAQUE DALLE CEDE APRES VOTRE PASSAGE !",
        "SAUTEZ PAR-DESSUS LES TROUS POUR TENIR.",
        "MORT SUBITE A 28S: PLUS DE REPARATION !",
        "COURIR", "SAUTER", "DASH"
    },
    {
        "meteor_blitz", "SURVIE",
        "FUYEZ LES ZONES ROUGES DES METEORES !",
        "RAMASSEZ LES CRISTAUX D'OR AU SOL.",
        "3 VIES - LE DASH PROTEGE UN INSTANT.",
        "BOUGER", "DASH", "DASH"
    },
    {
        "cow_toss", "LANCER",
        "FAITES TOURNER LA VACHE PUIS LANCEZ-LA !",
        "TRAVERSEZ LES ANNEAUX D'OR POUR BOOSTER.",
        "LACHEZ EN ZONE OR (ZONE ROUGE = GLISSE).",
        "AIDER ROT", "MASH ROT", "LANCER !"
    },
    {
        "carrot_plunge", "TIR",
        "TIREZ DES VENTOUSES SUR LES LAPINS !",
        "LAPIN OR = x3 PTS  |  BOMBE = PIEGE.",
        "ENCHAINEZ LES TIRS POUR UN COMBO x4 !",
        "VISER", "TIRER", "ESQUIVE"
    },
    {
        "rhythm_bwaah", "RYTHME",
        "APPUYEZ SUR LA TOUCHE AFFICHEE EN HAUT !",
        "SUIVEZ LE TEMPO DE LA BARRE DE RYTHME.",
        "SERIE DE REUSSITES = BONUS x4 !",
        "< GAU/DRO >", "SAUTE", "BWAAAH"
    },
    {
        "pig_rodeo", "COURSE",
        "BOUCLEZ 3 TOURS SUR VOTRE COCHON TURBO !",
        "SAUTEZ LA BOUE, PRENEZ LES CAROTTES.",
        "LES CAROTTES RECHARGENT VOTRE TURBO.",
        "DIRIGER", "TURBO", "SAUTER"
    },
    {
        "coin_frenzy", "COLLECTE",
        "RAMASSEZ PIECES (+1) ET RUBIS (+3) !",
        "LE COFFRE CENTRAL EXPLOSE EN CONTINU.",
        "EVITEZ LES BOMBES (-2P ET ETOURDI) !",
        "COURIR", "DASH", "DASH"
    },
    {
        "bumper_balls", "COMBAT",
        "EJECTEZ VOS RIVAUX HORS DE L'ILE !",
        "CHARGEZ EN BOULE SUR LE SOL QUI RETRECIT.",
        "RESTEZ AU CENTRE ET FRAPPEZ AU TURBO !",
        "ROULER", "TURBO", "TURBO"
    }
};

static const mg_guide_t g_mg_guide_fallback = {
    "", "MINI-JEU",
    "MARQUEZ LE PLUS DE POINTS POSSIBLE !",
    "RESTEZ CONCENTRE JUSQU'AU SIFFLET.",
    "UTILISEZ LE DASH POUR SURPRENDRE !",
    "BOUGER", "ACTION A", "ACTION B"
};

static const mg_guide_t *mg_guide_find(const char *id) {
    size_t i;
    size_t count = sizeof(g_mg_guides) / sizeof(g_mg_guides[0]);
    if (!id) return &g_mg_guide_fallback;
    for (i = 0; i < count; ++i) {
        if (strcmp(g_mg_guides[i].id, id) == 0) {
            return &g_mg_guides[i];
        }
    }
    return &g_mg_guide_fallback;
}
