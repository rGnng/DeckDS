#pragma once

#include <memory>

class DeckUi;

class MprisPlayer {
public:
    explicit MprisPlayer(DeckUi& app);
    ~MprisPlayer();

    void update(bool canControl);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
