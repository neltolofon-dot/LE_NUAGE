# Architecture

**Cible à implémenter**, sauf contrats et structure CMake disponibles. Aucun flux métier ci-dessous n’est opérationnel.

| Composant | Rôle cible | Propriétaire |
|---|---|---|
| `nimbus-contracts` | Types, interfaces, horloge/RNG, DTO et doubles de test | Nel ; changements coordonnés avec Steve |
| `nimbus-core` (alias PDF : `nimbus-coeur`) | Bibliothèque sans Widgets : modèle, réseau, ordonnanceur, réconciliation, IAM, analyseur, secrets, audit, facturation | Nel : architecture/F5/F6/F8/F9/F10 ; Steve : F1–F4/F11 |
| `nimbus-api` | TCP signé, authentification, limites, politiques, orchestration du cœur | Nel, F7 |
| `nimbus-console` | Administration et démonstration Qt via `IApiClient` | Nel, F12 |
| `hotes` | Hôtes simulés, pannes, état observé | Steve |
| `chacal` | Requêtes valides et hostiles locales via `IApiClient` | Nel |

```mermaid
flowchart LR
    Console[nimbus-console] --> Client[IApiClient]
    Chacal[chacal] --> Client
    Client --> API[nimbus-api / TCP local]
    API --> IAM[IAM et politiques]
    API --> Audit[Audit]
    API --> Engine[ICloudEngine / moteur Steve]
    Hosts[hotes] --> Engine
    Engine --> DB[(engine.sqlite)]
    IAM --> Sec[(iam / secrets / billing.sqlite)]
    Audit --> Log[(audit.sqlite)]
    Contracts[nimbus-contracts] -. types et interfaces .-> API
    Contracts -.-> Engine
    Contracts -.-> Console
```

Les services du cœur se répartissent en sous-domaines : le diagramme n’autorise aucun accès direct des clients aux bases. L’API ne lit pas `engine.sqlite`.

```mermaid
sequenceDiagram
    participant C as Console ou Chacal
    participant A as API
    participant P as IAM
    participant E as ICloudEngine
    participant J as Audit
    C->>A: Requête signée via IApiClient
    A->>A: Bornes, signature, nonce, débit
    A->>P: AuthContext + action
    P-->>A: Décision expliquée
    alt Autorisation
        A->>E: Opération avec AuthContext
        E->>E: Filtre locataire, transaction courte
        E-->>A: Result et explication
    else Refus
        A->>A: Erreur uniforme
    end
    A->>J: Trace sans secret
    J-->>A: Résultat append
    A-->>C: Réponse uniforme ou échec fermé
```

## Invariants et frontières

- Spécification désirée et statut observé restent distincts ; boucles de réconciliation idempotentes.
- Refus par défaut ; refus explicite prioritaire. Pas de locataire client faisant autorité : uniquement `AuthContext.tenant`.
- Isolation par construction, filtrage avant recherche, même erreur pour absent et étranger.
- Placements, autorisations et refus explicables ; aucune donnée étrangère dans l’explication.
- Horloge et flux RNG injectables, ordre des événements stable, simulation reproductible.
- Aucune VM réelle, aucune commande système, aucun appel à un système tiers ; préparation des dépendances en amont, exécution hors ligne.
- GUI consomme des snapshots par valeur produits par worker ; pas d’accès SQL ou socket dans le fil GUI. Signaux Qt mis en file, objet de contexte et durée de vie maîtrisés.
- Une connexion SQLite appartient à son thread ; un writer par base. Pas de transaction globale promise entre les bases : voir `DATABASE.md` pour le risque audit/mutation.
