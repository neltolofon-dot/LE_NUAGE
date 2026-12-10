# Protocole TCP local — F7

Implémentation : `nimbus-api/include/nimbus/api/{Protocol,Server}.hpp` et
`nimbus-api/src/{Protocol,Server}.cpp`. Les tests utilisent le véritable IAM et de
vraies connexions TCP localhost. Les doubles de moteur et d'audit sont réservés
aux tests ; l'exécutable autonome ne les utilise pas. Les résultats de validation
et les limites d'intégration sont consignés dans `PROGRESS-NEL.md`.

## Transport et enveloppe

Écoute uniquement sur `127.0.0.1` ; port configurable et identique côté clients, sans exposition externe. Console et Chacal utilisent `IApiClient`.

Chaque trame : longueur non signée sur **4 octets big-endian**, suivie d’exactement cette longueur d’octets JSON UTF-8. Longueur entre 1 et **1 MiB (1 048 576 octets)**. Accumuler les lectures partielles ; accepter plusieurs trames dans une lecture. Refuser avant allocation une longueur hors borne ; fermer la connexion si le cadrage est irrécupérable. Temps d’attente et nombre de connexions bornés.

Enveloppe requête : `method`, `path`, `params`, `keyId`, `timestamp`, `nonce`, `signatureHex`, `idempotencyKey`. `params` correspond au contenu métier compact de `ApiRequest.body`. `canonical` est **recalculé** par le serveur ; ne jamais faire confiance à des octets canoniques fournis par le client.

## Canonisation et signature

JSON compact canonique : clés d’objets triées récursivement par octets UTF-8, sans espaces ; ordre des tableaux conservé ; clés dupliquées interdites. Chaînes UTF-8 valides, échappement JSON déterministe (guillemets, antislash, contrôles ; contrôles en `\u00xx` minuscules), pas de normalisation Unicode implicite. Nombres de protocole entiers décimaux, sans zéro initial ni `-0`, dans int64 ; aucun flottant, NaN ou infini.

Méthode majuscule et chemin exact commençant par `/`, sans query string ni décodage alternatif. La chaîne signée est le JSON canonique de l’objet :

```json
{"keyId":"identifiant-public","method":"POST","nonce":"nonce-fictif","params":{},"path":"/resources","timestamp":1000}
```

Signature : **HMAC-SHA256** sur ces octets, avec la clé secrète du compte ; hexadécimal minuscule de 64 caractères. `keyId` identifie la clé sans la révéler ; comparaison en temps constant. La clé de signature ne circule jamais ; aucun secret ni jeton n'est écrit dans les journaux.

Précision de sécurité F7 : `keyId` est également signé afin de lier la preuve
à la clé configurée. Le champ `canonical` du DTO n'est jamais une autorité :
serveur et client reconstruisent la représentation depuis les champs validés.
Lorsqu'un jeton de session figure dans les paramètres, il est inclus dans la
signature pour empêcher sa substitution, mais ni ces octets ni leur empreinte
brute ne doivent être exportés dans l'audit. L'audit utilise une représentation
expurgée séparée. Une signature HMAC n'est pas une preuve de MFA.

Pour une création, `params` contient aussi la clé d’idempotence, donc elle est signée ; le champ d’enveloppe doit lui être identique. Adapter `ApiRequest.idempotencyKey` uint32 en chaîne décimale canonique pour `ICloudEngine` ; 0 signifie absence, création refusée sans clé non nulle. Une évolution vers des clés opaques exige modification coordonnée des contrats.

## Validation et protections

Bornes cibles : profondeur JSON ≤ 16, ≤ 128 paramètres au total (membres d’objets), tableaux ≤ 256 éléments, chaîne ≤ 64 KiB, chemin ≤ 2 048 octets, méthode ≤ 16 octets, nonce 16–128 caractères ASCII, keyId ≤ 128 octets. Rejeter champs inconnus, types invalides et actions inconnues. Valider profondeur/nombre en amont ou pendant parsing borné, pas après expansion illimitée.

Ces 128 membres restent la borne des **requêtes**. `TcpApiClient` utilise
`parseResponse` pour les réponses de listes/snapshots : 16 384 membres agrégés,
avec les mêmes bornes de trame, profondeur, chaînes et tableaux.

Horodatage en millisecondes `Tick` : fenêtre cible ±30 000 ms autour de l’horloge de sécurité convenue. Insérer atomiquement le nonce par principal authentifié ; conserver jusqu’à ce qu’aucune date admissible ne permette le rejeu. Refuser nonce déjà vu, signature fausse, session expirée/révoquée. Dans l'hôte autonome cette horloge est distincte du temps moteur simulé : une avance de simulation ne modifie ni l'anti-rejeu ni l'expiration des sessions.

Débit cible par tenant : seau de 100 jetons, renouvellement 20/s, une requête coûte un jeton ; paramètres configurables bornés. Ajouter limites globales et pré-authentification par connexion/origine pour les requêtes dont le tenant n’est pas encore vérifié.

Idempotence : persister `(tenant, clé, empreinte demande, résultat)` ; doublon identique restitue la réponse sans second effet ; contenu différent sous même clé : Conflict. Nouveau nonce pour une nouvelle tentative signée. Ne pas expirer une clé tant que cela peut dupliquer une création encore rejouable.

Tenant toujours issu d’`AuthContext` vérifié, jamais de `params`. Autorisation avant effet, refus par défaut ; audit de chaque appel, sans données sensibles. Les lectures/mutations d’identifiants étrangers sont indiscernables des inexistants.

Pour autoriser une lecture avec conditions sur les étiquettes ou le type,
l'API doit d'abord résoudre les métadonnées dans le périmètre du locataire
authentifié. Cette résolution reste interne : aucune ressource n'est renvoyée
avant décision IAM sur son véritable identifiant/type/étiquettes. Une liste
est filtrée ressource par ressource. Ne pas exiger un droit supplémentaire sur
un identifiant fabriqué à partir du locataire : cela invaliderait les politiques
de moindre privilège portant sur une ressource exacte.

## Réponses et statuts

JSON canonique avec `status`, `code`, `body`, `requestId` (voir `ApiResponse`). Erreur publique uniforme dans body : code stable, message public sobre, aucun `Error.detail`, SQL, chemin local ou trace de pile. Même corps, statut et forme pour ressource étrangère/inexistante ; éviter aussi les différences de traitement révélatrices.

| Statut applicatif (pas HTTP transport) | Usage |
|---|---|
| 200 / 201 / 202 | Succès / création / opération acceptée en cours |
| 400 | InvalidArgument, ValidationFailed, trame JSON invalide si réponse possible |
| 401 | Authentification absente/invalide, SignatureInvalid, Expired, ReplayDetected ; message public commun |
| 403 | Forbidden sur action sans révéler une ressource étrangère |
| 404 | NotFound, identique pour absent et étranger |
| 409 | Conflict, AlreadyExists |
| 412 | PreconditionFailed |
| 413 | Taille dépassée ; fermeture si trame non récupérable |
| 429 | RateLimited, QuotaExceeded |
| 500 / 503 | Internal ou StorageFailure / Unavailable ; aucune information interne |

Le code interne peut distinguer les causes pour l’audit, mais une famille d’erreurs d’authentification ne doit pas révéler comptes ou clés existants. Les codes `ErrorCode` 0–16 restent ceux des contrats. Les cas sans trame fiable peuvent se terminer par fermeture plutôt que réponse ; ils restent comptés et audités de façon bornée.

Couverture exécutée : vecteurs de canonisation/HMAC, fragmentation/coalescence
TCP, rejeu persistant, idempotence, bornes et erreurs uniformes. La reprise est
testée par réouverture de la base API avec un moteur double conservé et des
échecs d'audit injectés ; cela ne démontre pas une transaction distribuée ni la
reprise du moteur réel après destruction d'un processus.

## Routes exposées

| Route | Paramètres métier | Contrôle |
|---|---|---|
| `POST /sessions` | `durationMs` optionnel, de 1 à 3 600 000 ms | Signature valide d'une clé configurée pour un compte actif ; aucune identité/MFA déclarée par le client |
| `POST /roles/assume` | `sessionToken`, `roleId`, `durationMs` | IAM F5 sur le rôle du même locataire |
| `POST /sessions/revoke` | `sessionToken`, `sessionId` | Propre session ou droit IAM de révocation |
| `DELETE /sessions/<id>` | `sessionToken` | Même contrôle de révocation |
| `GET /resources` | `sessionToken` | Au plus 200 ressources, chacune autorisée avant retour |
| `GET /resources/<id>` | `sessionToken` | Lecture filtrée par locataire, décision IAM sur les métadonnées réelles |
| `POST /resources` | `sessionToken`, `idempotencyKey`, `kind`, `name`, `image`, `flavor`, `zone`, `cpuMilli`, `ramMiB`, `storageMiB`, `tags` ; `affinity`, `antiAffinity`, `priority` optionnels pour VM/conteneur | IAM création et lecture de chaque référence, quotas cumulés avant effet |
| `POST /resources/preview` | Même forme que création, clé enveloppe/paramètres concordante | Ordonnanceur réel sans création ; réponse `placed`, `host`, `explanation`, `rejections` |
| `POST /security-groups/<id>/configure` | `sessionToken`, clé fraîche `idempotencyKey`, `rules` | Groupe du locataire, IAM `resource:update`, au plus 64 règles persistantes ; remplacement transactionnel |
| `POST /security-groups/<id>/evaluate` | `sessionToken`, clé fraîche, `ingress`, `protocol`, `port`, `remote` | F2 stateful réel ; réponse `allowed` ; état de connexion borné et expirant |
| `POST /resources/<id>/traffic` | Mêmes paramètres de flux | IAM `resource:update` sur la VM et `resource:read` sur son groupe ; tracker distinct par VM |
| `GET /audit` | `sessionToken` requis ; `from`, `to`, `limit` optionnels | `nimbus:audit:read`, locataire issu de la session, au plus 200 lignes |
| `GET /audit/anomalies` | mêmes filtres | Alertes du locataire authentifié uniquement |
| `GET /audit.csv` | mêmes filtres | CSV protégé contre les formules, retour JSON `{"csv": "..."}` |

Les routes ajoutées le 10/12 (snapshots, désiré, réseaux, déploiements,
simulation privilégiée, politiques/analyse, coffre et factures) et leurs
permissions sont décrites dans `INTEGRATION-ENGINE.md`. `POST /resources`
accepte aussi Network (tag `nimbus/cidr` requis), SecurityGroup,
PublicAddress et Deployment. Cela n'implique pas un CRUD complet de l'appairage.
Le tag réservé `nimbus/securityGroup` rattache une nouvelle VM à un groupe actif
du même locataire, validé avant création. Ce tag et la VM sont persistés ensemble.
Cette convention d'intégration a reçu l'accord Nel/Steve confirmé par
l'utilisateur ; aucun contrat partagé ni schéma de Steve n'a été modifié.
Les listes d'affinité/anti-affinité contiennent au plus 32 identifiants de
ressources du même locataire, sans doublons ni conflit ; priorité de -1000 à 1000.
L'aperçu n'est ni une réservation ni une garantie d'admission : les quotas
cumulés complets sont revérifiés dans la création réelle avant effet.
Une règle de groupe possède exactement `ingress`/`stateful` booléens,
`protocol` (`tcp`, `udp`, `icmp`), `portFrom`/`portTo` entiers 0..65535 et `cidr`.
Les règles sont persistées dans la table existante `security_group_rules`,
filtrées par locataire, relues et revalidées avant chaque évaluation. Une règle
corrompue fait échouer l'opération ; un ensemble vide refuse tout flux.
Les connexions sont volatiles : après redémarrage, un retour seul ne bénéficie
pas d'une autorisation d'entrée antérieure. La reconfiguration invalide les
trackers du groupe, distincts pour chaque VM.
Une clé déjà exécutée sur configure/evaluate renvoie `Conflict`, jamais une
ancienne réponse interprétable comme une connexion encore active.
Les paramètres optionnels et leurs types restent strictement validés : ne pas
ajouter tenant, acteur, MFA ou rôle assumé aux paramètres.

Le jeton est inclus dans les paramètres signés pour les routes authentifiées.
Le compte associé à la clé de signature doit être celui de la session, y compris
pour un rôle assumé. La réponse de connexion fournit `sessionToken`, `sessionId`
et `expiresAt`. Les jetons ne sont pas stockés dans le journal d'idempotence API.

`TcpApiClient` implémente `IApiClient`, signe les champs et utilise une connexion
loopback bornée par appel. C'est un client synchrone : l'appeler depuis un worker,
jamais depuis le fil graphique. `canonical` et `signatureHex` du DTO ne remplacent
pas le recalcul par le client.

## Reprise et dépendances

`api.sqlite` appartient au thread serveur : `api_meta` conserve un seuil temporel
durable, `api_nonces` les nonces encore admissibles, `api_commands` les résultats
et états d'idempotence. Un recul d'horloge incompatible avec le seuil enregistré
provoque un refus, pas une remise à zéro de l'anti-rejeu. Les réservations
incertaines ne sont pas automatiquement recyclées ; voir
`INTEGRATION-SECURITY.md`.

`Server` reçoit des adaptateurs `ICloudEngine` et `IAuditLog`. L'hôte autonome
injecte désormais le véritable journal F9 et une clé d'audit indépendante via
`NIMBUS_AUDIT_KEY_FILE`. Une clé incorrecte, un journal altéré ou une erreur de
stockage refusent le succès ; le démarrage vérifie la chaîne. L'hôte injecte
également `RealCloudEngine`, le coffre, l'analyseur et la facturation réels.

La réponse `requestId` est l'identifiant public de corrélation à retrouver dans
`AuditEvent::requestHash`. Il est dérivé d'un aléa public, pas d'un secret ou du
message signé brut. Les requêtes répétées ont leur propre corrélation ; le
résultat d'idempotence restitué conserve celle de sa création d'origine.
L'événement de fin est sauvegardé intégralement dans `api_audit_delivery`, dans
la transaction du résultat et de l'état 2, pour préserver date/politique/origine.
Une ancienne réservation d'état 2 sans cette preuve n'est pas reconstituée
arbitrairement : elle reste indisponible et nécessite une réconciliation.

Les exports sont également bornés en octets : requête de journal 128 Kio
côté journal, CSV 256 Kio, projection JSON API 512 Kio avant cadrage de 1 Mio.
La vérification globale reste interne ; aucune route d'un locataire ne dévoile
la position d'une ligne appartenant à un autre.
