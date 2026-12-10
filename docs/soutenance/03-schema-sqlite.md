# Schéma SQLite du moteur

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Le moteur possède sa propre base, `engine.sqlite`, distincte de `iam.sqlite`,
`audit.sqlite`, `secrets.sqlite` et `billing.sqlite` (services de Nel). Le schéma
est créé par la migration unique
`nimbus-core/f1-resources/schema/001_initial.sql`, appliquée dans **une seule
transaction** par `f1::EngineDatabase::migrate()`.

## Conventions

- Identifiants : `BLOB` de 16 octets (`StrongId<Tag>`), jamais des entiers
  auto-incrémentés pour les entités métier.
- Temps : `INTEGER` en millisecondes simulées (`Tick`).
- Capacités : entiers `cpu_milli`, `ram_mib`, `storage_mib`, avec
  `CHECK (... >= 0)`.
- Aucune clé étrangère **inter-base** : les locataires et projets font autorité
  dans IAM. `tenant_refs` et `project_refs` sont des copies d'affichage locales.
- Toutes les requêtes sont préparées avec des valeurs liées ; aucune entrée
  utilisateur n'est concaténée dans le SQL.

## Vue d'ensemble

```mermaid
erDiagram
    tenant_refs ||--o{ project_refs : "possède"
    resources ||--|| resource_specs : "spécification"
    resources ||--|| resource_status : "état observé"
    resources ||--o{ resource_state_history : "transitions"
    resources ||--o{ resource_tags : "étiquettes"
    resources ||--o| networks : "si réseau"
    networks ||--o{ subnets : "sous-réseaux"
    subnets ||--o{ ip_allocations : "adresses"
    resources ||--o| security_groups : "si groupe"
    security_groups ||--o{ security_group_rules : "règles"
    resources ||--o| public_addresses : "si adresse publique"
    resources ||--o| volumes : "si volume"
    resources ||--o| deployments : "si déploiement"
    hosts ||--o{ placements : "héberge"
    resources ||--o| placements : "placée sur"

    tenant_refs {
        BLOB id PK
        TEXT label
        INTEGER created_at
    }
    project_refs {
        BLOB id PK
        BLOB tenant_id
        TEXT name
        INTEGER created_at
    }
    hosts {
        BLOB id PK
        TEXT zone
        TEXT name
        INTEGER cpu_milli
        INTEGER ram_mib
        INTEGER storage_mib
        INTEGER state
        INTEGER created_at
    }
    resources {
        BLOB id PK
        BLOB tenant_id
        BLOB project_id
        BLOB deployment_id
        INTEGER kind
        TEXT name
        INTEGER created_at
        INTEGER updated_at
    }
    resource_specs {
        BLOB resource_id PK
        INTEGER desired
        TEXT image
        TEXT template
        TEXT zone
        INTEGER cpu_milli
        INTEGER ram_mib
        INTEGER storage_mib
        BLOB pinned_host
        INTEGER priority
        TEXT affinity
        TEXT anti_affinity
        INTEGER generation
    }
    resource_status {
        BLOB resource_id PK
        INTEGER observed
        INTEGER since
        TEXT detail
        BLOB placed_on
        INTEGER generation
    }
    resource_state_history {
        INTEGER id PK
        BLOB resource_id
        INTEGER at
        INTEGER from_state
        INTEGER to_state
        TEXT reason
    }
    resource_tags {
        BLOB resource_id PK
        TEXT key PK
        TEXT value
    }
    networks {
        BLOB resource_id PK
        BLOB tenant_id
        TEXT cidr
    }
    subnets {
        BLOB id PK
        BLOB tenant_id
        BLOB network_id
        TEXT cidr
    }
    ip_allocations {
        BLOB subnet_id PK
        TEXT address PK
        BLOB tenant_id
        BLOB resource_id
        INTEGER reserved
        INTEGER expires_at
    }
    security_groups {
        BLOB resource_id PK
        BLOB tenant_id
        BLOB network_id
    }
    security_group_rules {
        INTEGER id PK
        BLOB group_id
        INTEGER ingress
        TEXT protocol
        INTEGER port_from
        INTEGER port_to
        TEXT cidr
        INTEGER stateful
    }
    public_addresses {
        BLOB resource_id PK
        BLOB tenant_id
        TEXT address
    }
    volumes {
        BLOB resource_id PK
        BLOB tenant_id
        INTEGER size_mib
        BLOB attached_to
    }
    deployments {
        BLOB resource_id PK
        BLOB tenant_id
        INTEGER desired_instances
        INTEGER min_instances
        INTEGER max_instances
        INTEGER up_threshold
        INTEGER down_threshold
        INTEGER cooldown_ms
        TEXT template_name
        TEXT version
        TEXT previous_version
    }
    placements {
        BLOB resource_id PK
        BLOB tenant_id
        BLOB host_id
        TEXT strategy
        TEXT explanation
        INTEGER priority
        INTEGER at
    }
    chaos_events {
        INTEGER sequence PK
        INTEGER at
        TEXT type
        TEXT subject
        TEXT detail
        INTEGER seed
    }
    idempotency_keys {
        BLOB tenant_id PK
        TEXT key PK
        TEXT fingerprint
        BLOB resource_id
        INTEGER created_at
    }
    schema_migrations {
        INTEGER version PK
        TEXT name
        TEXT checksum
        INTEGER applied_at
    }
```

## Dictionnaire des tables

| Table | Rôle | Points durs |
|---|---|---|
| `schema_migrations` | version, nom, checksum, date d'application | un checksum modifié fait échouer le démarrage |
| `tenant_refs` | copie locale d'un locataire IAM | jamais source d'autorité |
| `project_refs` | copie locale d'un projet | `UNIQUE (tenant_id, name)` |
| `hosts` | flotte physique simulée, globale | `state` observé, capacité entière |
| `resources` | racine de toute ressource | `tenant_id` porté par la ligne |
| `resource_specs` | état désiré et gabarit | `desired`, capacité, affinités, génération |
| `resource_status` | état observé | `placed_on`, détail, génération |
| `resource_state_history` | journal des transitions | `ON DELETE CASCADE` |
| `resource_tags` | étiquettes clé/valeur | clé primaire composite |
| `networks` | réseau privé et CIDR | `tenant_id` dupliqué pour filtrage |
| `subnets` | sous-réseaux d'un réseau | supprimés avec le réseau |
| `ip_allocations` | adresses allouées | PK `(subnet_id, address)`, unicité par sous-réseau |
| `security_groups` | groupe lié éventuellement à un réseau | suppression en cascade |
| `security_group_rules` | règles ingress/egress | ports bornés 0..65535 |
| `public_addresses` | adresse publique | index unique sur `address` |
| `volumes` | volume et taille | `size_mib >= 0` |
| `deployments` | configuration F4 persistée | seuils, refroidissement, versions |
| `placements` | décision de placement | une ligne par ressource, explication conservée |
| `chaos_events` | journal F11 | `sequence` unique, `seed` pour le rejeu |
| `idempotency_keys` | création idempotente | PK `(tenant_id, key)`, empreinte de la requête |

## Index notables

- `idx_resources_tenant (tenant_id, kind, id)` : filtrage locataire **avant**
  toute recherche.
- `idx_resources_project`, `idx_resources_deployment` : vues par projet et
  déploiement.
- `idx_status_placed (placed_on)` : ressources d'un hôte.
- `idx_history_resource (resource_id, at, id)` : ordre stable de l'historique.
- `idx_networks_tenant`, `idx_subnets_network`, `idx_ip_owner`.
- `idx_sg_rules_group`, `idx_public_address`, `idx_placements_host`,
  `idx_placements_tenant`.

## Règles de connexion et de transaction

- **Une connexion par `EngineDatabase`**, confinée au thread qui l'a ouverte.
  Un usage croisé lève `nimbus::contracts::InternalException`.
- `PRAGMA journal_mode = WAL`, `foreign_keys = ON`, `busy_timeout` borné.
- Les écritures passent par de courtes transactions ; une création de ressource
  écrit la racine, la spécification, le statut, les étiquettes et la clé
  d'idempotence dans la même transaction.
- `ResourceStore::place` vérifie d'abord que la ressource appartient au
  locataire, puis insère le placement et met à jour `resource_status.placed_on`.
- Aucune transaction globale n'est promise entre `engine.sqlite` et les bases
  IAM/audit : ce risque est documenté dans `docs/DATABASE.md`.

## Ce que le schéma ne prouve pas

Le schéma et ses accès sont testés par `f1.resources` et `f1.store`
(création, lecture, isolation, idempotence, placements, adresses,
déploiements, journal de chaos). En revanche :

- `DeploymentController` (F4) ne persiste pas encore ses réplicas dans
  `deployments` / `placements` ; il travaille en mémoire.
- `hotes` n'écrit pas `chaos_events` : la scène 3 utilise `ChaosGenerator` en
  mémoire. `ResourceStore::appendEvent` est testée séparément.
- `engine.sqlite` n'est pas encore alimentée par l'API : le raccordement à
  `ICloudEngine` reste à faire.
