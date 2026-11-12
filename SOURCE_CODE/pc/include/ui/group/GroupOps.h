#pragma once

class QWidget;

// Whole-group operations: copying one, and pouring one into another.
//
// Kept out of mainwindow_groups.cpp on purpose. That file is upstream Throne's,
// and every line added to it is paid for again at the next merge; the tab menu
// gains two entries and nothing else.
namespace UI::GroupOps {
    // Copies a group and every profile in it, so the copy can be tested,
    // filtered or emptied without touching the original. Profiles are cloned,
    // not shared: a duplicate whose members are the same rows would report one
    // set of test results for both groups, which is the opposite of why anyone
    // duplicates a group.
    //
    // Auxiliary group links (quarantine, chains, alive) are deliberately not
    // copied - the duplicate makes its own on first use, rather than filing its
    // rejects into the original's quarantine.
    //
    // Returns the new group's id, or -1 when nothing was created.
    int Duplicate(int groupID, QWidget* parent);

    // Moves every profile of `sourceID` into a group the user picks, then offers
    // to delete the source, which is empty by then. Moves rather than copies:
    // merging is meant to end with one group holding what two used to, and a
    // copy would leave the duplicates behind that merging exists to avoid.
    //
    // Returns true when profiles were moved.
    bool Merge(int sourceID, QWidget* parent);

    // Clears the subscription blacklist of `groupID` after user confirmation.
    // Returns true when cleared.
    bool ClearBlacklist(int groupID, QWidget* parent);

    // Rebuilds profiles from all blacklist entries of `groupID` and puts them into
    // a new normal group named "Retest: <group name> <yyyy-MM-dd>".
    // Returns the new group's id, or -1 on failure/cancel.
    int CreateFromBlacklist(int groupID, QWidget* parent);
} // namespace UI::GroupOps
