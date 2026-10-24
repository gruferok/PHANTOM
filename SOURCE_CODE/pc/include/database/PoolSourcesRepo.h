#pragma once

#include "Database.h"
#include "include/database/entities/PoolSource.h"

#include <QHash>
#include <QList>
#include <map>
#include <memory>
#include <mutex>

namespace Configs {
    // The pool's sources, plus the per-profile bookkeeping the pool needs:
    // which source a profile came from, and when a run last rejected it.
    //
    // That bookkeeping lives in its own table rather than as columns on
    // `profiles`. The profile row is written through four separate paths
    // upstream, including a batch insert struct, and threading two more fields
    // through all of them would put this fork's code inside a file upstream
    // rewrites often. A side table joined on the profile id costs one lookup
    // and keeps the merge clean.
    class PoolSourcesRepo {
    private:
        Database& db;
        mutable std::mutex mutex;
        mutable std::map<int, std::shared_ptr<PoolSource>> memMap;

        void createTables() const;
        [[nodiscard]] bool sourcesColumnExists(const char* columnName) const;
        void saveToDatabase(const PoolSource* source, int id) const;
        std::shared_ptr<PoolSource> loadFromDatabase(int id) const;
        int NewSourceID() const;

    public:
        explicit PoolSourcesRepo(Database& database);

        [[nodiscard]] static std::shared_ptr<PoolSource> NewSource();

        bool AddSource(std::shared_ptr<PoolSource>& source);

        std::shared_ptr<PoolSource> GetSource(int id) const;

        void DeleteSource(int id);

        [[nodiscard]] QList<int> GetAllSourceIds() const;

        bool Save(const std::shared_ptr<PoolSource>& source);

        // --- per-profile pool bookkeeping ---------------------------------

        // Records which source a pooled profile came from. The owner decides
        // who may delete it later: a source that no longer lists a server may
        // remove it, another source's refresh may not.
        void SetOwner(int profileID, int sourceID) const;

        // profile id -> owning source id, for every profile the pool tracks.
        [[nodiscard]] QHash<int, int> Owners() const;

        // owning source id for a single profile, or -1 if unowned.
        [[nodiscard]] int GetOwner(int profileID) const;

        void Forget(int profileID) const;

        // Stamps the moment a run rejected the profile. The pool reads it to
        // decide whether a source may bring the profile back yet.
        void MarkQuarantined(int profileID, qint64 when) const;

        // 0 when the profile was never quarantined, or has since been released.
        [[nodiscard]] qint64 QuarantinedAt(int profileID) const;

        void ClearQuarantine(int profileID) const;

        // --- bulk forms ---------------------------------------------------
        //
        // A run files tens of thousands of profiles at once, and the one-row
        // forms above cost a statement - and therefore a transaction and a WAL
        // write - each. These write in chunks, which is the difference between
        // seconds and a quarter of an hour, and they are the reason the pool can
        // be reconciled without the write queue standing up on its own.
        void SetOwnerBatch(const QList<QPair<int, int>>& profileAndSource) const;

        void MarkQuarantinedBatch(const QList<int>& profileIDs, qint64 when) const;

        void ClearQuarantineBatch(const QList<int>& profileIDs) const;

        // Every stamp at once, for the same reason Owners() exists: asking per
        // profile turns reconciling the pool into one query per server.
        [[nodiscard]] QHash<int, qint64> QuarantineStamps() const;

        // --- what each source lists ---------------------------------------

        // Replaces one source's listing. Only called for a source that was read
        // in full: a source that half-answered keeps the listing it had, for the
        // same reason it keeps the right to retire servers - what it failed to
        // fetch is not evidence that it stopped listing anything.
        void ReplaceListings(int sourceID, const QList<int>& profileIDs) const;

        // Drops listings for sources that no longer exist. Profiles are taken
        // care of by the foreign key; a deleted source is not.
        void ForgetListingsOfMissingSources(const QList<int>& existingSourceIDs) const;

        // Per source: how many servers it lists at all.
        [[nodiscard]] QHash<int, int> ListedCounts() const;

        // Per source: how many of the servers it lists are in `aliveGroupID`,
        // and how many of those are listed by no other source.
        void AliveCounts(int aliveGroupID, QHash<int, int>& alive, QHash<int, int>& uniqueAlive) const;
    };
} // namespace Configs
