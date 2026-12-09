# Protocole TCP local — spécification à implémenter

**Le serveur TCP n’est PAS encore implémenté. Ce document est la SPEC à implémenter**, pas une description de service disponible. Les choix chiffrés ci-dessous précisent les bornes laissées ouvertes par le PDF.

## Transport et enveloppe

Écoute uniquement sur `127.0.0.1` ; port configurable et identique côté clients, sans exposition externe. Console et Chacal utilisent `IApiClient`.

Chaque trame : longueur non signée sur **4 octets big-endian**, suivie d’exactement cette longueur d’octets JSON UTF-8. Longueur entre 1 et **1 MiB (1 048 576 octets)**. Accumuler les lectures partielles ; accepter plusieurs trames dans une lecture. Refuser avant allocation une longueur hors borne ; fermer la connexion si le cadrage est irrécupérable. Temps d’attente et nombre de connexions bornés.

Enveloppe requête : `method`, `path`, `params`, `keyId`, `timestamp`, `nonce`, `signatureHex`, `idempotencyKey`. `params` correspond au contenu métier compact de `ApiRequest.body`. `canonical` est **recalculé** par le serveur ; ne jamais faire confiance à des octets canoniques fournis par le client.

## Canonisation et signature

JSON compact canonique : clés d’objets triées récursivement par octets UTF-8, sans espaces ; ordre des tableaux conservé ; clés dupliquées interdites. Chaînes UTF-8 valides, échappement JSON déterministe (guillemets, antislash, contrôles ; contrôles en `\u00xx` minuscules), pas de normalisation Unicode implicite. Nombres de protocole entiers décimaux, sans zéro initial ni `-0`, dans int64 ; aucun flottant, NaN ou infini.

Méthode majuscule et chemin exact commençant par `/`, sans query string ni décodage alternatif. La chaîne signée est le JSON canonique de l’objet :

```json
{"method":"POST","nonce":"nonce-fictif","params":{},"path":"/resources","timestamp":1000}
```

Signature : **HMAC-SHA256** sur ces octets, avec la clé secrète du compte ; hexadécimal minuscule de 64 caractères. `keyId` identifie la clé sans la révéler ; comparaison en temps constant. Ni clé secrète ni jeton secret dans la signature canonique ou les journaux.

Pour une création, `params` contient aussi la clé d’idempotence, donc elle est signée ; le champ d’enveloppe doit lui être identique. Adapter `ApiRequest.idempotencyKey` uint32 en chaîne décimale canonique pour `ICloudEngine` ; 0 signifie absence, création refusée sans clé non nulle. Une évolution vers des clés opaques exige modification coordonnée des contrats.

## Validation et protections

Bornes cibles : profondeur JSON ≤ 16, ≤ 128 paramètres au total (membres d’objets), tableaux ≤ 256 éléments, chaîne ≤ 64 KiB, chemin ≤ 2 048 octets, méthode ≤ 16 octets, nonce 16–128 caractères ASCII, keyId ≤ 128 octets. Rejeter champs inconnus, types invalides et actions inconnues. Valider profondeur/nombre en amont ou pendant parsing borné, pas après expansion illimitée.

Horodatage en millisecondes `Tick` : fenêtre cible ±30 000 ms autour de l’horloge convenue. Insérer atomiquement le nonce par principal authentifié ; conserver jusqu’à ce qu’aucune date admissible ne permette le rejeu. Refuser nonce déjà vu, signature fausse, session expirée/révoquée. La politique temporelle doit fonctionner avec l’horloge simulée des scènes.

Débit cible par tenant : seau de 100 jetons, renouvellement 20/s, une requête coûte un jeton ; paramètres configurables bornés. Ajouter limites globales et pré-authentification par connexion/origine pour les requêtes dont le tenant n’est pas encore vérifié.

Idempotence : persister `(tenant, clé, empreinte demande, résultat)` ; doublon identique restitue la réponse sans second effet ; contenu différent sous même clé : Conflict. Nouveau nonce pour une nouvelle tentative signée. Ne pas expirer une clé tant que cela peut dupliquer une création encore rejouable.

Tenant toujours issu d’`AuthContext` vérifié, jamais de `params`. Autorisation avant effet, refus par défaut ; audit de chaque appel, sans données sensibles. Les lectures/mutations d’identifiants étrangers sont indiscernables des inexistants.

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

À produire avant compatibilité revendiquée : vecteurs de canonisation/HMAC communs client/serveur, tests fragmentation TCP, rejeu, idempotence, bornes, erreurs uniformes et crash/reprise.
