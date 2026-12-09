#pragma once

class Actor;

struct ActorOwnerComponent {
    // the game's entity owns its actor; Falcon's actors belong to the server and own their entity
    Actor *mActor;
};
