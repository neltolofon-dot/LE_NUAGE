# Nimbus — design system de la console

Direction « clarté professionnelle » appliquée à `nimbus-console` (Qt 6 Widgets,
C++17). Ce document décrit les décisions visuelles et leur implémentation. Il ne
promet aucune fonctionnalité : les données affichées restent celles de l’API
locale signée ; une valeur indisponible est montrée comme indisponible.

## 1. Principes

- **Sobriété opérationnelle** : fond très clair, surfaces blanches, un seul bleu
  d’action, aucun néon ni dégradé décoratif hors panneau de connexion.
- **Hiérarchie explicite** : titre de page, sous-titre d’intention, carte,
  libellé discret, valeur. Les états observés ne sont jamais confondus avec les
  états souhaités.
- **Densité maîtrisée** : grille 4/8/12/16/24/32, cibles cliquables d’au moins
  32 px, tableaux lisibles à 1280×720.
- **Honnêteté visuelle** : aucun bouton décoratif, aucun chiffre inventé. Les
  jauges sans mesure affichent « — » ou 0 % selon la réponse réelle du service.
- **Mouvement utile uniquement** : transitions de page et pulsation de
  topologie brèves ; option « Réduire les animations » persistée.
- **Offline complet** : polices système, icônes SVG embarquées, aucun appel
  réseau au chargement. Aucun emoji-icône.

## 2. Marque

- Signature : **Cloud Control Platform**.
- Slogan : **Complex infrastructure. Simple control.**
- Logotype : « Nimbus » + signature, nuage vectoriel original.
- Fichiers : `nimbus-console/assets/brand/logo-mark.svg`,
  `app-icon.svg`, `login-illustration.svg`.
- L’illustration de connexion est un dessin vectoriel propre à Nimbus (nuage,
  anneau de contrôle, nœuds simulés), pas une capture ni un asset tiers.

## 3. Jetons

Source unique : `nimbus-console/include/nimbus/console/DesignTokens.hpp` et
`src/DesignTokens.cpp`. Les pages consomment `design::palette()` ou les rôles
du thème ; seuls les widgets peints (topologie, jauges) gardent quelques
teintes dérivées, localisées dans leur code de peinture.

### Couleurs

| Rôle | Jeton | Valeur |
|---|---|---|
| Action | `primary` | `#2459E0` |
| Action survol | `primaryHover` | `#1D4ED8` |
| Action pressée | `primaryPressed` | `#1741A6` |
| Action douce | `primarySoft` | `#EAF0FF` |
| Bordure douce d’action | `primarySoftBorder` | `#D5E2FF` |
| Fond application | `background` | `#F5F7FB` |
| Surface | `surface` | `#FFFFFF` |
| Surface secondaire | `surfaceMuted` | `#F8FAFD` |
| Bordure | `border` | `#E1E7EF` |
| Bordure forte | `borderStrong` | `#CBD5E1` |
| Texte principal | `textPrimary` | `#10213D` |
| Texte secondaire | `textSecondary` | `#64748B` |
| Texte tertiaire | `textTertiary` | `#94A3B8` |
| Succès | `success` / `successSoft` | `#0F9F78` / `#E9F8F2` |
| Avertissement | `warning` / `warningSoft` | `#D97706` / `#FEF4E6` |
| Danger | `danger` / `dangerSoft` | `#DC2626` / `#FDECEC` |
| Panneau de connexion | `loginStart` → `loginEnd` | `#0B1B3A` → `#143C90` |

Les tons sémantiques (`running`, `ready`, `healthy`, `present`, `degraded`,
`pending`, `failed`, `error`, `stopped`, `neutral`) sont mappés une seule fois
dans `Theme.cpp` et exposés par `ui::pill`, `ui::stateTone`.

### Typographie

- Interface : `Inter`, puis `Noto Sans`, `Segoe UI`, `Arial`.
- Technique : `JetBrains Mono`, puis `DejaVu Sans Mono`, `Liberation Mono`.
  JetBrains Mono n’est pas installée sur la machine de validation : le repli
  monospace système est utilisé, sans substitution silencieuse d’une police
  différente par page.
- Échelle : titre de page 26 px demi-gras, titre de carte 16 px, corps 13 px,
  détail 12 px, méta 11 px, eyebrow 10–11 px capitales espacées.
- Les montants et capacités ne sont jamais mis en forme avec une devise
  inventée : « unités serveur » est explicite.

### Espacement, rayons, élévation

- Espacements : 4, 8, 12, 16, 24, 32 px (`design::spacing`).
- Rayons : 6, 8, 10, 12 px (`design::radius`) ; contrôles 8, cartes 10–12.
- Ombres : `ui::addShadow` avec flou 24–32 px, décalage vertical 4–6 px,
  opacité faible (≤ 8 %). Aucune ombre portée sur le texte.
- Séparateurs : 1 px `border`, jamais de double trait.

## 4. Implémentation du thème

- `Theme.hpp/.cpp` : feuille QSS générée à partir des jetons (substitution des
  placeholders), palette `QPalette`, style `Fusion`, application au
  `QApplication`.
- `theme::apply()` installe la feuille et la palette ; `theme::repolish()`
  réévalue les propriétés dynamiques (`active`, `variant`, `pill`, `tone`,
  `connected`, `collapsed`) après changement d’état.
- `QSettings` conserve les préférences d’interface `ui/reduceMotion` et
  `ui/sidebarCollapsed`. Aucun secret, jeton ni donnée métier n’est écrit dans
  les préférences.
- La préférence de mouvement est lue avant chaque transition ; aucune animation
  n’est lancée si la réduction est active.
- Aucun SQL, aucun appel réseau et aucune décision métier dans le thème.

## 5. Composants

Fichiers : `Components.hpp/.cpp`, `PagesCommon.hpp/.cpp`, `ResourceModel.hpp/.cpp`.

| Composant | Rôle |
|---|---|
| `Sidebar` | Navigation 9 pages, logo, espace de travail, session. Réduction animée 248 ↔ 84 px, état persisté par `QSettings` ; bouton menu. |
| `Topbar` | Fil d’Ariane, recherche globale, locataire, pastille de session, actualisation, menu utilisateur. |
| `KpiCard` | Valeur, indice et pastille d’état ; jamais de valeur simulée. |
| `GaugeWidget` | Remplissage/fragmentation réels, anneau QPainter, « — » si inconnu. |
| `CreateResourceDialog` | Création typée avec validation locale des bornes, payload exact. |
| `CreateSecretDialog` | Nom + valeur masquée ; jamais de valeur réaffichée. |
| `ConfirmDialog` | Confirmation des écritures, variante danger. |
| `DesiredStateDialog` | Changement d’état désiré avec explication. |
| `ui::emptyState` | État vide illustré par icône SVG, texte et action facultative. |
| `ui::card`, `ui::divider`, `ui::pill`, `ui::button` | Briques de mise en page et variantes `primary`, `secondary`, `ghost`, `danger`. |
| `ResourceModel` / `ResourceFilter` | Table Model/View filtrée par texte, état et type. |
| `TopologyWidget` | QPainter : zones, nœuds, liens, zoom, pan, sélection clavier/souris, pulsation des changements. |

Les formes (`QFrame#card`, `QPushButton[variant=…]`, `QLabel[pill=…]`) sont
stylées dans `Theme.cpp`. Les tests s’appuient sur des `objectName` stables et
sur quelques textes fonctionnels : ils ne testent pas des pixels.

## 6. Pages

Toutes les pages vivent dans un `QStackedWidget` du shell et sont enveloppées
d’un `QScrollArea` pour rester utilisables à 1280×720. Chaque page expose
`reset()` ; la déconnexion purge modèles, files et secrets.

1. **Connexion** — panneau de marque + formulaire (port, identifiant, secret
   masqué), erreurs sobres, aucun secret conservé après succès.
2. **Vue d’ensemble** — métriques `/dashboard`, portée, réservations, activité
   récente issue du journal, lien topologie.
3. **Ressources** — arbre/table filtré, compteur, détail (identifiant, type,
   souhaité/observé, capacité, placement, étiquettes), création auditée.
4. **Topologie** — snapshot réel, loupe, recentrage, légende, sélection et
   inspection ; aucune position inventée hors zones reçues.
5. **Identités et accès** — répertoire, groupes, rôles, éditeur JSON coloré,
   validation serveur, installation idempotente, simulateur de décision.
6. **Centre de sécurité** — audit filtrable, anomalies, export CSV, analyse de
   privilèges et question « qui peut… ? », réponse brute du moteur.
7. **Coffre de secrets** — liste, détail, révélation temporaire explicite,
   historique des versions, rotation confirmée.
8. **Facturation** — quotas/consommation, facture vérifiable sur période,
   recalcul, export PDF base64.
9. **Laboratoire** — avance d’horloge simulée, injection d’événement,
   chronologie, déploiement (révision, charge, santé).
10. **Paramètres** — réduction des animations, menu compact, état de session,
    fermeture, informations de version.

## 7. Mouvement et accessibilité

- Transitions de page : fondu court (170 ms) via `QGraphicsOpacityEffect`,
  désactivé par l’option de réduction.
- Sidebar : largeur animée 190 ms `OutCubic`.
- Topologie : pulsation des ressources modifiées (520 ms), jamais permanente.
- Raccourcis : `Ctrl+1`…`Ctrl+9` (pages), `Ctrl+R` (actualiser), `Ctrl+K`
  (recherche), `Ctrl+,` (paramètres).
- Focus clavier visible sur les contrôles ; la topologie répond aux flèches,
  `+`/`-` et à la molette.
- Contrastes choisis pour texte principal/secondaire sur fond clair ; les
  pastilles combinent couleur et libellé, jamais la couleur seule.
- L’option « Réduire les animations » est accessible dans Paramètres et
  persiste entre les sessions.

## 8. Assets et ressources

- `nimbus-console/resources.qrc` embarque **46 SVG** : 3 fichiers de marque,
  43 icônes (navigation, états, actions, domaines).
- Préfixe `/` ; chemins `:/assets/brand/...` et `:/assets/icons/...`.
- `Q_INIT_RESOURCE(resources)` est appelé par `MainWindow` car la bibliothèque
  d’UI est statique ; les icônes restent disponibles dans les tests et le
  binaire final.
- Qt6 SVG est fourni par le plugin système `libqsvg.so` ; aucune dépendance
  réseau ni téléchargement à l’exécution.

## 9. Vérification visuelle réalisée

Les captures sont produites par les tests widgets (`QWidget::grab()` sous
`QT_QPA_PLATFORM=offscreen`) avec le serveur API local réel et le jeu de
démonstration identifié (`reseau-alpha`, `vm-demo-1-alpha`, `vm-demo-2-alpha`).
Elles ne contiennent aucun secret réel : le secret de test est fictif et masqué
après création.

- Trois tailles : **1280×720**, **1366×768**, **1920×1080**.
- Pages capturées : connexion, vue d’ensemble, ressources (filtre démo),
  topologie, identités, sécurité, secrets, facturation, laboratoire, paramètres.
- Dialogues capturés : création de ressource, création de secret.
- Contrôle de non-débordement horizontal : largeur minimale du contenu ≤ largeur
  du viewport de chaque `QScrollArea` visible, aux trois tailles.
- Navigation testée par clics réels, `Ctrl+3`, `Ctrl+K`, réduction/déploiement
  de la sidebar et confirmation modale.
- Dossier : `/tmp/opencode/f12-captures/` (artefacts de validation, non
  versionnés).

## 10. Limites connues

- Pas de thème sombre ni de sélecteur de densité ; la direction est unique.
- JetBrains Mono absente de la machine : repli monospace documenté.
- Les captures sont des rendus Qt hors écran, pas des photographies d’un écran
  physique ; elles valident la mise en page, pas la calibration d’un moniteur.
- Pas de test sur écran haute densité (facteur d’échelle > 1) ni sur Windows.
- Pas de validation par un jury externe ; la direction artistique a été
  appliquée directement, le sous-agent designer ayant atteint sa limite
  fournisseur.
- Les états vides et erreurs sont couverts par les parcours existants, mais
  toutes les combinaisons rares (réseau interrompu pendant une rotation, par
  exemple) ne sont pas capturées.
