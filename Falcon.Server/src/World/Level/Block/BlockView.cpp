#include "World/Level/Block/BlockView.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Level.h"

BlockView::BlockView(Level &level, const ServerPlayer &viewer) : mLevel(&level) {
    if (!viewer.getShownBlocks().isEmpty())
        mShown = &viewer.getShownBlocks();
}

const BlockState *BlockView::peekBlockPtr(int32_t x, int32_t y, int32_t z, int layer) const {
    if (mShown != nullptr) {
        if (const BlockState *shown = mShown->find(x, y, z, layer))
            return shown;
    }
    return mLevel->peekBlockPtr(x, y, z, layer);
}

std::vector<AxisAlignedBB> BlockView::getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor) const {
    return mLevel->getCollisionBoxes(area, actor, mShown);
}

void BlockView::getCollisionBoxes(const AxisAlignedBB &area, const Actor *actor,
                                  std::vector<AxisAlignedBB> &out) const {
    mLevel->getCollisionBoxes(area, actor, out, mShown);
}

LiquidInfo BlockView::getLiquidInfo(int32_t x, int32_t y, int32_t z) const {
    return mLevel->getLiquidInfo(x, y, z, mShown);
}

Vector3f BlockView::getLiquidFlowVector(const Vector3i &position) const {
    return mLevel->getLiquidFlowVector(position, mShown);
}
