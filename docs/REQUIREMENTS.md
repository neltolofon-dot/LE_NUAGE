# Exigences et critères d’acceptation

Source : cahier des charges, parties 4 et 6 (pages 8–12). Chaque ligne est obligatoire.
**Reprise finale du 10/12 depuis `9404389` : la matrice réconciliée et les
résultats actuels sont dans [FINAL-VALIDATION.md](FINAL-VALIDATION.md).**
Les statuts ci-dessous sont conservés comme historique, pas comme état courant.
La matrice initiale ci-dessous conserve les critères du socle ; pour F1–F11, Chacal et l'aperçu F12,
l'aperçu F12 et les aspects couverts de S1/S2/S3/S5/S7/S8/S9, les suivis en fin de document remplacent le
statut initial. Aucun test IAM ne valide le moteur cloud réel ni les scènes finales.

## Critères fonctionnels et état initial — historique

| ID | Responsable | Critères d’acceptation | Statut |
|---|---|---|---|
| F1 — Modèle de ressources | Steve | Locataires, projets ; hôtes avec processeurs, mémoire, disque, zone et état ; VM et conteneurs avec gabarit, image et état ; volumes, réseaux privés, groupes de sécurité et adresses publiques. Hiérarchie polymorphe ; chaque ressource possède identifiant unique non devinable, propriétaire, étiquettes, état et historique. Persistance SQLite et requêtes préparées. | non implémenté |
| F2 — Réseaux privés | Steve | Arithmétique CIDR écrite par l’équipe : analyse, plage, appartenance, chevauchement, découpage en sous-réseaux. Allocation/libération sans collision ni fuite, adresses spéciales réservées. Groupes de sécurité à états, règles entrantes/sortantes et réponse autorisée à une connexion autorisée. Réseaux de locataires isolés ; appairage seulement sans chevauchement et avec consentement des deux propriétaires. | non implémenté |
| F3 — Ordonnanceur | Steve | Placement selon ressources disponibles, zones, affinité/anti-affinité, quotas et priorités. Au moins deux stratégies interchangeables ; explication du placement ou refus, avec motifs d’exclusion des hôtes. Après panne, replacement par priorité ; préemption de faible priorité possible si politique autorise. Mesure du remplissage et de la fragmentation. | non implémenté |
| F4 — Réconciliation | Steve | Spécification désirée et statut observé distincts pour chaque ressource ; contrôleurs des écarts. Déploiements de N machines identiques maintenues en vie et remplacées à disparition. Autoscaling sur charge simulée avec hystérésis et refroidissement. Mise à jour progressive par vagues, contrôle de santé et retour arrière automatique sur échec. | non implémenté |
| F5 — Identités, accès, politiques | Nel | Utilisateurs, groupes, rôles ; politiques JSON avec effet autorisation/refus, jokers d’actions/ressources, conditions d’adresse d’origine, plage horaire, étiquette et authentification renforcée. Ordre refus explicite > autorisation explicite > refus implicite ; plafonds utilisateur/rôle respectés. Rôles assumables par jetons temporaires limités et révocables. Simulateur : « X peut-il faire A sur R ? », « pourquoi pas ? », « qui peut accéder à R ? ». Validation avant enregistrement : syntaxe, actions connues, jokers raisonnables. | non implémenté |
| F6 — Analyseur de privilèges | Nel | Graphe des permissions et recherche de chemins d’élévation, notamment modification de ses politiques, rôle plus puissant, transmission d’un rôle à une ressource contrôlée. Signalement des politiques trop larges, comptes inactifs, rôles inutilisés et corrections proposées. Pour chaque chemin : suite d’actions, politiques concernées et correction minimale. | non implémenté |
| F7 — API | Nel | TCP local ; méthode, chemin, paramètres, horodatage et nonce canonisés et signés avec clé secrète du compte. Anti-rejeu par nonce et fenêtre temporelle ; limitation par locataire ; idempotence des créations. Même réponse pour ressource inexistante ou étrangère ; aucune information interne dans les erreurs. Validation et bornes de taille, profondeur JSON et nombre de paramètres. | non implémenté |
| F8 — Secrets | Nel | Coffre par locataire, versions et rotation. Chaque secret chiffré par clé de locataire protégée par enveloppe, via bibliothèque cryptographique éprouvée téléchargée par l’équipe. Politiques d’accès appliquées ; lecture journalisée sans valeur du secret. | non implémenté |
| F9 — Audit et détection | Nel | Chaque appel : qui, quoi, origine, date, résultat et politique appliquée ; journal chaîné par condensats. Détection des rafales, énumérations inexistantes, refus répétés et origines inhabituelles. Export CSV protégé contre injection de formule. | non implémenté |
| F10 — Mesure, quotas, facturation | Nel | Mesure périodique : heures de calcul par gabarit, stockage et trafic. Quotas souples/durs. Tarifs par paliers, facture PDF, calculs entiers, arrondis documentés ; recalcul indépendant de vérification. | non implémenté |
| F11 — Pannes et chaos | Steve | Pannes d’hôte, zone, liaison ; latences et pertes simulées reproductibles par graine. Dégradation propre, services critiques prioritaires, réparation automatique par contrôleurs et état clair dans la console. | non implémenté |
| F12 — Console Qt | Nel | Arbre Model/View filtré par locataire, état, étiquette. Topologie dessinée : zones, hôtes, machines, réseaux et flux, couleurs d’état et animation des réparations. Éditeur de politiques avec coloration, validation en direct et simulateur. Tableau de bord remplissage, coûts, appels/seconde et alertes. Aucun traitement long dans le fil UI. | partiel — suivi en fin de document |

## Critères de sécurité et état initial — historique

Les propriétaires ci-dessous portent la preuve ; les frontières communes nécessitent intégration avec l’autre responsable.

| ID | Responsable | Preuve d’acceptation exigée | Statut |
|---|---|---|---|
| S1 — Authentification | Nel | Refuser signature absente, falsifiée, trop ancienne ou rejouée ; les secrets ne circulent jamais. | non implémenté |
| S2 — Politiques exactes | Nel | Batterie de tests : priorité du refus explicite, autorisation explicite, refus implicite, jokers, conditions, limites de permissions. | non implémenté |
| S3 — Isolation | Nel + Steve | Un locataire ne peut lire, modifier ni détecter l’existence d’une ressource étrangère ; erreurs uniformes. | non implémenté |
| S4 — Escalade | Nel | Au moins trois chemins détectés dans un jeu fautif ; corrections supprimant ces chemins. | non implémenté |
| S5 — Jetons temporaires | Nel | Expiration, impossibilité de modification, aucun droit supérieur au rôle assumé, révocation. | non implémenté |
| S6 — Secrets protégés | Nel | Chiffrement au repos par clé propre au locataire ; aucune valeur dans journaux ou erreurs. | non implémenté |
| S7 — Contrôle des ressources | Nel + Steve | Quotas, débit par locataire et limites de taille empêchant la monopolisation. | non implémenté |
| S8 — Entrées hostiles | Nel + Steve | Requêtes, politiques et plans réseau malformés, démesurés ou récursifs refusés proprement, sans plantage ni consommation excessive. | non implémenté |
| S9 — Audit | Nel | Chaque appel dans un journal chaîné ; toute modification détectée et localisée. | non implémenté |
| S10 — Mémoire et concurrence | Nel + Steve | Aucune erreur ni fuite sur toutes les scènes ; absence de course critique sous outil de détection. | non implémenté |

## Exigences transversales et rendus

C++17 ou plus récent, `-Wall -Wextra` sans avertissement ; Qt6 Widgets/Network/Sql, CMake, SQLite via QtSql et Git. Classes encapsulées, au moins deux hiérarchies polymorphes réelles avec destructeurs virtuels et `override`, RAII sans allocation brute sauf Qt, contrôle des fuites, composant générique maison et usage justifié STL/algorithmes/lambdas. Hiérarchie d’exceptions, erreurs traitées, fichiers robustes, fonctions courtes, `const` et opérateurs pertinents.

Boucle réactive, signaux personnalisés et connexions avec contexte ; QMainWindow, docks ou onglets, layouts imbriqués, dialogues standard et deux dialogues personnalisés minimum. Widget dessiné maison (`paintEvent`/QPainter), souris et clavier ; QTimer pour simulation/expirations/rafraîchissement, QSettings, modèle personnalisé et proxy tri/filtre. TCP délimité authentifié et borné ; retours clairs, erreurs sobres, raccourcis et confirmation des destructions.

Tout est fictif, local, sans Internet pendant la démonstration ; aucune commande système pour simuler les ressources. Entrées hostiles, secrets jamais en clair, déterminisme par graine et argent entier. Chaque membre doit comprendre l’ensemble ; le PDF prévoit trois étudiants, tandis que la répartition locale actuellement connue nomme Nel et Steve seulement : compléter l’identité/contribution du troisième dans le rapport sans l’inventer.

Rendre rapport papier relié, PowerPoint, dépôt Git avec historique et archive reproductible ; sept scènes séparables et enchaînables. Rapport : garde (trois noms, année 2026–2027), résumé/table, besoin, architecture/classes/séquences/base, formats/protocoles, réalisation, menaces/preuves S1–S10/limites, tests/performances, installation/versions, contributions, conclusion, annexes/sources/licences. Oral 10 min, simulation 20 min, questions 15 min. Prévoir deux machines ou secours rejouable hors réseau. Citer les reprises et déclarer les outils d’aide ; aucune cible réelle.

## Suivi de livraison IAM — remplace les statuts initiaux concernés

| Exigence | Réalisation / preuve | Périmètre restant |
|---|---|---|
| F5 | IAM QtSql, utilisateurs/groupes/rôles et associations persistants ; validation JSON, jokers contrôlés, conditions origine/temps/étiquette/MFA, priorité Deny, plafonds utilisateur/rôle, délégations révocables, simulateurs. Tests réels `core.iam_policy`, `core.iam_persistence`, `core.iam_sessions`. | Provisionnement local, pas encore de routes TCP. Simulation sans MFA/origine explicites : hypothèse restrictive annoncée. Plafond financier non nul : refus conservateur, pas encore de mesure F10. |
| S2 | Tests de priorité Deny, refus implicite, allow, motifs invalides, conditions et bornes CPU/RAM/stockage/utilisateur. | Intégration API et scénarios de soutenance. |
| S5 | Jetons opaques CSPRNG, empreintes en SQLite ; expiration, révocation immédiate et rôle assumé borné. Les champs de contexte altérés ne peuvent accroître les droits. | Émission après authentification signée dans F7 ; l'émission actuelle est du provisionnement local de confiance. |
| S3 — IAM seulement | Associations et pièces jointes de politiques filtrées par locataire ; identité issue de la session authentifiée, tests de refus inter-locataires. | Recherches des ressources réelles et erreurs réseau uniformes avec Steve/F7. |
| S8 — politiques seulement | JSON borné, champs/types/conditions invalides rejetés ; corruption de politique persistée : refus par défaut. | Trames TCP, plans CIDR moteur, limites de débit et autres fichiers. |

Commandes, résultats exacts et limites de validation : [PROGRESS-NEL.md](PROGRESS-NEL.md).

## Suivi de livraison F7

| Exigence | Réalisation et preuve | Limites |
|---|---|---|
| F7 | Serveur/client TCP loopback, cadrage borné, JSON strict, canonisation entière et HMAC-SHA256 OpenSSL ; véritable IAM, sessions signées à l'émission, nonce persistant, débit global/locataire, idempotence persistante des créations de ressources. Tests `api.protocol`, `api.tcp`. | Moteur réel et audit F9 à injecter ; l'hôte autonome ne les simule pas et refuse les succès correspondants. |
| S1 — API | Signature incorrecte et rejouée, horodatage hors fenêtre, recul d'horloge après redémarrage, jeton expiré/révoqué et compte de signature différent : refus vérifiés sur TCP réel. | Loopback signé, sans chiffrement TLS du transport. La clé de signature ne circule pas ; les jetons sont transmis localement. HMAC seul ne prouve pas MFA. |
| S3 — frontière API | Réponses identiques absent/étranger, identité issue du jeton et de la clé configurée ; lecture exacte autorisée sans droit global, liste filtrée ; refus de champs d'identité injectés. | Preuves avec moteur double de test tenant-scopé ; moteur de Steve encore à intégrer. |
| S7 — API | Limites des connexions, trames, buffers et requêtes ; débit global et locataire, y compris connexion ; journal de nonces/idempotence borné, saturation refusée. | Quotas de placement et facturation restent F3/F10. Débit en mémoire : budget réinitialisé au redémarrage, nonces/idempotence restent persistants. |
| S8 — réseau | UTF-8 strict (y compris tronqué), doublons JSON, flottants, profondeur/taille/types/champs invalides refusés ; fragmentation et trames coalescées testées. | Ne valide pas les plans réseau ni tous les autres formats métier. |

Validation finale : compilation Debug depuis un dossier vierge avec `-Werror`,
CTest **11/11** (36,59 s), ASan avec détection des fuites **11/11** (69,03 s),
codes de sortie 0 ; aucun avertissement détecté. S9 (chaîne/détection) et S10
global ne sont pas revendiqués. Reprise d'idempotence : effet incertain bloqué,
résultat connu avec audit en attente récupérable sans réexécution.

## Suivi de livraison F9 et aperçu graphique

| Exigence | Réalisation et preuve | Limites |
|---|---|---|
| F9 | Journal SQLite réel via `IAuditLog`, chaîne HMAC-SHA256 et tête signée incluant les alertes ; qui/quoi/origine réelle/date/résultat/politique/corrélation. Rafales, énumération, refus répétés, origines inhabituelles et rejeu ; détection locataire/origine multi-comptes, déduplication par fenêtre. Export CSV sûr et borné. | Clé externe nécessaire ; l'historique ne prouve pas sa propre fraîcheur après restauration d'une ancienne copie complète valide. |
| S9 | Tests d'altération de champs, types SQLite, port, tête, alertes, suppression milieu/fin/tables ; première entrée fautive localisée, refus d'extension d'une chaîne compromise. Reprise avec clé correcte et refus avec clé incorrecte. | Pas d'immuabilité face à un acteur contrôlant stockage, clé et sauvegardes ; pas d'atomicité distribuée. |
| S3/S8 — audit | Routes d'audit autorisées IAM et filtrées par contexte ; entrées, requêtes, tailles de sortie et CSV validés. Preuve de fin différée persistée et contrôlée avant livraison ; aucun secret/empreinte de secret dans le journal. | Les garanties du moteur de Steve restent à intégrer ; profil de lancement et import privé actuellement Linux/POSIX. |
| F12 — aperçu uniquement | Console Qt avec état honnête des modules, connexion signée, lecture réelle du journal/anomalies via API dans des workers, secret masqué et erreurs sobres. | Arbre de ressources complet, QPainter, éditeur de politiques, simulateur intégré et tableau de bord complet non réalisés. |

Validation finale commune : configuration Debug vierge en `-Werror`,
CTest **13/13** (37,65 s), ASan avec détection des fuites **13/13** (72,98 s),
codes de sortie 0, aucun avertissement détecté. L'hôte autonome a également été
testé sur TCP : connexion 201, audit/CSV 200, moteur absent 503 ; le lanceur de
console a été démarré sur la session graphique. TSan et soutenance complète
non exécutés ; ne pas revendiquer S10 global.

## Intégration de la PR moteur — validation Linux

Le commit `1e555e98648ddb5e5669c4af78e086a9db3f0481` est intégré dans
`feat/security-console`, en conservant les sources et tests de Steve et de Nel.
Les statuts suivants remplacent les mentions initiales « non implémenté » :

| Exigence | État vérifié dans cette branche | Preuves / limites |
|---|---|---|
| F1 | Implémentation moteur intégrée et testée | `f1.resources`, `f1.store` : modèle polymorphe, SQLite, isolation, idempotence ; correction des bindings entiers 64 bits pour Linux avec régression au-delà de 2^53. |
| F2 | Implémentation moteur intégrée et testée | `f2.cidr`, `f2.ipam`, `f2.pairing`, `f2.security_group` : CIDR/IPAM, consentement, isolation et groupes à états. |
| F3 | Implémentation moteur intégrée et testée | `f3.scheduler`, `f3.strategies` : deux stratégies, explications, priorités, préemption et quotas par interface ; budget local dans la scène 2, pas F10. |
| F4 | Implémentation moteur intégrée et testée | `f4.reconciler`, `f4.autoscaler`, `f4.deployment` : convergence, hystérésis/refroidissement et mise à jour/rollback. |
| F11 | Implémentation moteur intégrée et testée | `f11.chaos_generator`, `hotes.scenes` : chaos déterministe, pannes/réparation, latence et pertes comme états simulés. |
| S3/S8 — moteur | Couverture moteur ajoutée aux preuves IAM/API | Recherches filtrées, plans CIDR invalides, allocations et contraintes testés ; parcours API vers moteur encore à relier. |
| S10 — portée testée | ASan exécuté sur les deux développements et les quatre scènes | 26/26 tests ASan et CLI scènes 1–4 sans erreur détectée ; TSan et les sept scènes complètes restent à réaliser. |

Compilation finale depuis dossiers vierges Debug et ASan, `-Werror`, aucun
avertissement : **26/26 Debug** (43,16 s), **26/26 ASan** (87,93 s), sorties 0.
Les quatre scènes CLI passent aussi sous ASan : **34 + 27 + 23 + 14 = 98**
contrôles, zéro échec. Deux transcripts Debug de graine `20261209` sont
identiques octet pour octet.

Il s'agit des scènes moteur via `hotes`, pas encore de scènes pilotées par la
console/API ni d'une facture F10. Le cahier des charges comporte **sept scènes**,
pas dix ; S1–S10 sont les propriétés de sécurité.


## Suivi F12 — lot du 10/12

| Élément | État vérifié | Limites |
|---|---|---|
| F12 — parcours Qt | Connexion signée, tableau de bord, ressources filtrables, topologie QPainter, éditeur JSON coloré et validé, politiques/identités/secrets/facture/audit/simulation via `IApiClient` dans des workers. Tests widgets sur TCP réel. | Grille d'actions JSON pour certaines opérations avancées ; pas de dialogues dédiés pour chaque association IAM. |
| Reprise F4 | Journal horodaté avec bande d'IDs et config sérialisée ; rejeu exact après redémarrage pendant scaling/rollout/rollback, projection sans duplication. | Anciens déploiements sans journal refusés de façon ciblée ; pas de rejeu du monde ni de la facturation. |
| Qt | QMainWindow à onglets, Model/View/proxy, QPainter, souris/clavier, QTimer, QSettings, signaux/slots avec contexte, confirmation des changements. | Aucun branding définitif ; style existant conservé. |

## Refonte premium de la console — 10/12/2026

Cette section remplace la ligne « Qt » ci-dessus pour le branding et la mise en
page. Elle ne déclare pas F12 entièrement terminé : les limites fonctionnelles
sont conservées en fin de section.

| Élément | État vérifié | Limites |
|---|---|---|
| Design system | Jetons centralisés (`DesignTokens`), thème QSS/QPalette (`Theme`), composants réutilisables, pages séparées, aucun SQL. Palette imposée respectée ; montants en unités serveur entières. | Pas de thème sombre ni de densité configurable. |
| Marque et assets | Logotype, icône, illustration, signature et slogan ; 46 SVG embarqués dans `resources.qrc`, 100 % hors ligne. | Aucun asset tiers ; aucune capture d’écran physique. |
| Shell et navigation | Sidebar réductible 9 pages, fil d’Ariane, recherche, locataire, session, panneau contextuel, états chargement/vide/erreur, raccourcis `Ctrl+1..9`, `Ctrl+R`, `Ctrl+K`, `Ctrl+,`. | Préférences locales limitées à la réduction des animations et à la sidebar ; pas de thème sombre. |
| Vue d’ensemble | Métriques `/dashboard` réelles, portée, réservations, activité issue du journal ; aucune valeur inventée. | Remplissage/fragmentation à 0 % si le moteur ne fournit pas de mesure. |
| Ressources et topologie | Table Model/View filtrée, détail réel, création auditée ; topologie QPainter avec zoom, pan, sélection, légende, recentrage et pulsation des changements. | Placement limité aux zones/hôtes reçus ; pas de flux réseau dessinés faute de données. |
| Identités et accès | Répertoire, associations, éditeur JSON coloré, validation serveur, installation idempotente, simulateur de décision. | Pas de suppression d’utilisateurs/groupes/rôles/politiques ; créations et associations ciblées. |
| Sécurité | Audit filtrable, anomalies, CSV, analyse de privilèges et question de simulation via le moteur réel. | Analyse limitée aux données renvoyées par l’API ; pas de graphe global interactif. |
| Secrets | Liste, détail, révélation temporaire explicite, versions, rotation confirmée ; valeur jamais réaffichée. | Pas d’effacement de version ; secret de test fictif seulement dans les tests. |
| Facturation | Quotas/usage, facture vérifiable, recalcul, export PDF base64 ; périodes entières. | Pas de paiement ni de devise ; unités serveur explicites. |
| Laboratoire et paramètres | Avance d’horloge, injection, chronologie, révision/charge/santé de déploiement, réduction des animations, session. | Commandes simulées locales ; pas de rejeu facturation. |
| Validation visuelle | 38 captures réelles Qt (10 pages × 3 tailles + dashboard/politiques + 2 dialogues) sous `QT_QPA_PLATFORM=offscreen`, contrôle de non-débordement, navigation clavier/souris. Debug 35/35 (59,76 s) et ASan 35/35 (101,79 s), `-Werror`, sorties 0. | Captures hors écran ; pas de haute densité ni Windows ; pas de jury externe. |

La refonte ne change ni `ApiSession`/`IApiClient`, ni les contrats, ni les
travaux de Steve. Le correctif `/policies/validate` empêche seulement l’ajout
d’une clé d’idempotence refusée par le serveur. Les limites F12 restent :
opérations IAM avancées non exposées au-delà des parcours cités, rejeu F4 limité
au monde moteur (pas la facturation), anciens déploiements sans journal refusés,
`api_commands.state0` non rouvert, pas d’atomicité distribuée, pas de TSan, pas
de Windows, sept scènes PDF non déclarées terminées. Aucune fusion vers `main`.

## Reprise de livraison et conformité — 10/12/2026

La source PDF a été relue intégralement et son extraction fraîche comparée au
texte de référence (sortie 0). Les contrats partagés, les fichiers métier de
Steve et les tests préexistants sont conservés.

- **F2/F3** : nouvelles frontières TCP réelles pour contraintes d'affinité,
  anti-affinité et priorité, aperçu de placement expliqué, groupes stateful et
  trafic de VM. Règles persistantes dans la table existante, tracker distinct par
  VM, connexions non restaurées après redémarrage. La convention du tag
  `nimbus/securityGroup` et l'accès préparé à la table existante ont reçu
  l'accord Nel/Steve confirmé explicitement par l'utilisateur.
- **F10/S7/S8** : recalcul sans appel à `invoice`, formule distincte, bornes de
  période et arithmétique vérifiée, quotas persistés mal typés/négatifs refusés.
  Tests ajoutés : mesures maximales, overflow cumulatif, paliers/arrondis,
  réactivation depuis `Absent`, huit clients concurrents et retry identique.
- **Scènes** : bibliothèque/CLI `nimbus-demo` et parcours Laboratoire, via
  `IApiClient`/TCP/services réels dans une fixture privée. Une chaîne partage sa
  région ; un nouveau lancement réinitialise uniquement ses données temporaires.
  La simulation de privilèges reste hypothétique et fondée sur le graphe réel ;
  elle n'est pas une exploitation offensive ni une élévation effective de session.
- **F12/S10** : worker de soutenance et fermeture de page non bloquante,
  vérification GUI d'une réussite réelle et des preuves, captures hors écran.
  Les résultats finaux Debug/ASan/TSan sont consignés dans `FINAL-VALIDATION.md`,
  sans extrapoler d'une simple configuration ou des anciens doubles.

Réserves obligatoires restantes : table plutôt qu'arbre hiérarchique de
ressources, flux réseau non dessinés, interventions du jury sur la fixture non
entièrement paramétrables depuis le parcours automatique. Les mesures conservent
le gabarit, mais les lignes de facture regroupent les quantités par métrique.
Ne pas déclarer une conformité universitaire intégrale sur la seule base des
tests verts. Aucun rollback global ni atomicité distribuée n'est revendiqué.

**S10 bloquant au terme du lot (historique, dépassé au freeze)** : suite
complète alors Debug 44/44, ASan 40/44 et TSan 31/44. Le nettoyage OpenSSL
identifié a ensuite passé les 10 tests concernés en Debug et ASan/fuites et
trois répétitions du cas de fuite ; le contrôle TSan ciblé échouait toujours.
Ces chiffres sont remplacés par le résultat du freeze — Debug 44/44,
ASan 44/44, TSan 38/44 (6 échecs conservés) — publié dans
`FINAL-VALIDATION.md` et `docs/evidence/final/`. S10 reste non validé.
