#pragma once

#include <memory>

class DeckUi;

class MprisPlayer {
public:
    explicit MprisPlayer(DeckUi& app);
    ~MprisPlayer();

    void update(bool canControl);
    bool ready() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
