// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "vulkan_native_resource_registry.h"

#include <core/graphics/vulkan/backend.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


VulkanNativeResourceRegistry::VulkanNativeResourceRegistry(Alloc::GlobalArena& arena)
    : m_arena(arena)
    , m_bufferNativeIdentities(0u, Hasher<u64>(), EqualTo<u64>(), arena)
    , m_textureNativeIdentities(0u, Hasher<VkImage>(), EqualTo<VkImage>(), arena)
    , m_bdaNodesByBuffer(0u, Hasher<const Buffer*>(), EqualTo<const Buffer*>(), arena)
{}

VulkanNativeResourceRegistry::~VulkanNativeResourceRegistry()noexcept{
    BdaIntervalNode* curr = m_bdaRoot;
    m_bdaRoot = nullptr;
    while(curr){
        if(curr->left){
            BdaIntervalNode* left = curr->left;
            curr->left = left->right;
            left->right = curr;
            curr = left;
        }else{
            BdaIntervalNode* next = curr->right;
            curr->~BdaIntervalNode();
            m_arena.deallocate(curr, alignof(BdaIntervalNode), sizeof(BdaIntervalNode));
            curr = next;
        }
    }
    m_bdaNodesByBuffer.clear();
}


b8 VulkanNativeResourceRegistry::tryRegisterBuffer(VkBuffer nativeBuffer, Buffer& buffer){
    if(nativeBuffer == VK_NULL_HANDLE)
        return false;

    const u64 nativeIdentity = Object(nativeBuffer).integer;
    NothrowScopedLock lock(m_bufferNativeIdentityMutex);
    return m_bufferNativeIdentities.emplace(nativeIdentity, MakeNotNull(&buffer)).second;
}

void VulkanNativeResourceRegistry::unregisterBuffer(const VkBuffer nativeBuffer, Buffer& buffer)noexcept{
    if(nativeBuffer == VK_NULL_HANDLE)
        return;

    const u64 nativeIdentity = Object(nativeBuffer).integer;
    NothrowScopedLock lock(m_bufferNativeIdentityMutex);
    const auto found = m_bufferNativeIdentities.find(nativeIdentity);
    if(found != m_bufferNativeIdentities.end() && found.value().get() == &buffer)
        m_bufferNativeIdentities.erase(found);
}

b8 VulkanNativeResourceRegistry::tryRegisterTexture(VkImage nativeImage, Texture& texture){
    if(nativeImage == VK_NULL_HANDLE)
        return false;

    NothrowScopedLock lock(m_textureNativeIdentityMutex);
    return m_textureNativeIdentities.emplace(nativeImage, MakeNotNull(&texture)).second;
}

void VulkanNativeResourceRegistry::unregisterTexture(const VkImage nativeImage, Texture& texture)noexcept{
    if(nativeImage == VK_NULL_HANDLE)
        return;

    NothrowScopedLock lock(m_textureNativeIdentityMutex);
    const auto found = m_textureNativeIdentities.find(nativeImage);
    if(found != m_textureNativeIdentities.end() && found.value().get() == &texture)
        m_textureNativeIdentities.erase(found);
}

b8 VulkanNativeResourceRegistry::isTextureRegistered(const VkImage nativeImage, const Texture& texture)const noexcept{
    if(nativeImage == VK_NULL_HANDLE)
        return false;

    NothrowScopedLock lock(m_textureNativeIdentityMutex);
    const auto found = m_textureNativeIdentities.find(nativeImage);
    return found != m_textureNativeIdentities.end() && found.value().get() == &texture;
}

struct VulkanBdaTree{
    using Node = VulkanNativeResourceRegistry::BdaIntervalNode;

    [[nodiscard]] static u64 ComputeEndAddress(const u64 baseAddress, const u64 byteSize)noexcept{
        return (baseAddress > Limit<u64>::s_Max - byteSize)
            ? Limit<u64>::s_Max
            : (baseAddress + byteSize);
    }

    [[nodiscard]] static i32 Height(const Node* node)noexcept{
        return node ? node->height : 0;
    }

    static void UpdateSummary(Node* node)noexcept{
        const i32 leftHeight = Height(node->left);
        const i32 rightHeight = Height(node->right);
        node->height = 1 + (leftHeight > rightHeight ? leftHeight : rightHeight);
        node->minBaseAddress = node->left ? node->left->minBaseAddress : node->baseAddress;
        u64 maxEnd = node->endAddress;
        if(node->left && node->left->maxEndAddress > maxEnd)
            maxEnd = node->left->maxEndAddress;
        if(node->right && node->right->maxEndAddress > maxEnd)
            maxEnd = node->right->maxEndAddress;
        node->maxEndAddress = maxEnd;
    }

    [[nodiscard]] static i32 BalanceFactor(const Node* node)noexcept{
        return node ? (Height(node->left) - Height(node->right)) : 0;
    }

    [[nodiscard]] static Node* RotateRight(Node* y)noexcept{
        Node* x = y->left;
        Node* t2 = x->right;
        x->right = y;
        y->left = t2;
        UpdateSummary(y);
        UpdateSummary(x);
        return x;
    }

    [[nodiscard]] static Node* RotateLeft(Node* x)noexcept{
        Node* y = x->right;
        Node* t2 = y->left;
        y->left = x;
        x->right = t2;
        UpdateSummary(x);
        UpdateSummary(y);
        return y;
    }

    [[nodiscard]] static Node* Rebalance(Node* node)noexcept{
        UpdateSummary(node);
        const i32 balance = BalanceFactor(node);
        if(balance > 1){
            if(BalanceFactor(node->left) < 0)
                node->left = RotateLeft(node->left);
            return RotateRight(node);
        }
        if(balance < -1){
            if(BalanceFactor(node->right) > 0)
                node->right = RotateRight(node->right);
            return RotateLeft(node);
        }
        return node;
    }

    [[nodiscard]] static b8 KeyLess(const u64 lhsBase, const Buffer* lhsBuf, const u64 rhsBase, const Buffer* rhsBuf)noexcept{
        if(lhsBase != rhsBase)
            return lhsBase < rhsBase;
        return lhsBuf < rhsBuf;
    }

    [[nodiscard]] static Node* Insert(Node* root, Node* node)noexcept{
        if(!root){
            node->left = nullptr;
            node->right = nullptr;
            node->height = 1;
            UpdateSummary(node);
            return node;
        }
        if(KeyLess(node->baseAddress, node->buffer, root->baseAddress, root->buffer))
            root->left = Insert(root->left, node);
        else
            root->right = Insert(root->right, node);
        return Rebalance(root);
    }

    [[nodiscard]] static Node* DetachMin(Node* root, Node*& outMin)noexcept{
        if(!root->left){
            outMin = root;
            Node* right = root->right;
            outMin->left = nullptr;
            outMin->right = nullptr;
            outMin->height = 1;
            return right;
        }
        root->left = DetachMin(root->left, outMin);
        return Rebalance(root);
    }

    [[nodiscard]] static Node* Remove(const u64 baseAddress, const Buffer* buffer, Node* root, Node*& outRemoved)noexcept{
        if(!root)
            return nullptr;
        if(KeyLess(baseAddress, buffer, root->baseAddress, root->buffer)){
            root->left = Remove(baseAddress, buffer, root->left, outRemoved);
            return Rebalance(root);
        }
        if(KeyLess(root->baseAddress, root->buffer, baseAddress, buffer)){
            root->right = Remove(baseAddress, buffer, root->right, outRemoved);
            return Rebalance(root);
        }

        outRemoved = root;
        Node* replacement = nullptr;
        if(!root->left || !root->right){
            replacement = root->left ? root->left : root->right;
        }else{
            Node* successor = nullptr;
            Node* newRight = DetachMin(root->right, successor);
            successor->left = root->left;
            successor->right = newRight;
            replacement = Rebalance(successor);
        }
        outRemoved->left = nullptr;
        outRemoved->right = nullptr;
        return replacement;
    }
};

void VulkanNativeResourceRegistry::registerBufferDeviceAddress(const u64 deviceAddress, const u64 byteSize, Buffer& buffer){
    if(deviceAddress == 0u || byteSize == 0u){
        unregisterBufferDeviceAddress(buffer);
        return;
    }

    NothrowScopedLock lock(m_bufferDeviceAddressMutex);
    const u64 endAddress = VulkanBdaTree::ComputeEndAddress(deviceAddress, byteSize);
    const auto found = m_bdaNodesByBuffer.find(&buffer);
    if(found != m_bdaNodesByBuffer.end()){
        BdaIntervalNode* existing = found.value();
        BdaIntervalNode* detached = nullptr;
        m_bdaRoot = VulkanBdaTree::Remove(existing->baseAddress, &buffer, m_bdaRoot, detached);
        FOUNDATION_ASSERT(detached == existing);
        if(detached){
            detached->baseAddress = deviceAddress;
            detached->byteSize = byteSize;
            detached->endAddress = endAddress;
            detached->minBaseAddress = deviceAddress;
            detached->maxEndAddress = endAddress;
            detached->buffer = &buffer;
            detached->left = nullptr;
            detached->right = nullptr;
            detached->height = 1;
            m_bdaRoot = VulkanBdaTree::Insert(m_bdaRoot, detached);
            return;
        }
    }

    const auto inserted = m_bdaNodesByBuffer.emplace(&buffer, nullptr);
    void* memory = m_arena.allocate(alignof(BdaIntervalNode), sizeof(BdaIntervalNode));
    if(!memory){
        if(inserted.second)
            m_bdaNodesByBuffer.erase(inserted.first);
        return;
    }
    BdaIntervalNode* node = new(memory) BdaIntervalNode{
        .baseAddress = deviceAddress,
        .byteSize = byteSize,
        .endAddress = endAddress,
        .minBaseAddress = deviceAddress,
        .maxEndAddress = endAddress,
        .buffer = &buffer,
        .left = nullptr,
        .right = nullptr,
        .height = 1,
    };
    inserted.first.value() = node;
    m_bdaRoot = VulkanBdaTree::Insert(m_bdaRoot, node);
}

void VulkanNativeResourceRegistry::unregisterBufferDeviceAddress(Buffer& buffer)noexcept{
    NothrowScopedLock lock(m_bufferDeviceAddressMutex);
    const auto found = m_bdaNodesByBuffer.find(&buffer);
    if(found == m_bdaNodesByBuffer.end())
        return;

    BdaIntervalNode* target = found.value();
    m_bdaNodesByBuffer.erase(found);

    BdaIntervalNode* removed = nullptr;
    m_bdaRoot = VulkanBdaTree::Remove(target->baseAddress, &buffer, m_bdaRoot, removed);
    if(removed){
        removed->~BdaIntervalNode();
        m_arena.deallocate(removed, alignof(BdaIntervalNode), sizeof(BdaIntervalNode));
    }
}

b8 VulkanNativeResourceRegistry::resolveBufferDeviceAddress(const u64 deviceAddress, Buffer*& outRetainedBuffer, u64& outByteOffset)const noexcept{
    outRetainedBuffer = nullptr;
    outByteOffset = 0u;
    if(deviceAddress == 0u)
        return false;

    NothrowScopedLock lock(m_bufferDeviceAddressMutex);
    if(!m_bdaRoot || deviceAddress < m_bdaRoot->minBaseAddress || deviceAddress >= m_bdaRoot->maxEndAddress)
        return false;

    struct Frame{
        const BdaIntervalNode* node = nullptr;
        b8 rightVisited = false;
    };
    Frame stack[96];
    usize sp = 0u;
    stack[sp++] = Frame{ m_bdaRoot, false };
    while(sp > 0u){
        Frame& top = stack[sp - 1u];
        const BdaIntervalNode* node = top.node;
        if(!top.rightVisited){
            top.rightVisited = true;
            if(
                deviceAddress >= node->baseAddress
                && node->right
                && deviceAddress >= node->right->minBaseAddress
                && deviceAddress < node->right->maxEndAddress
                && sp < (sizeof(stack) / sizeof(stack[0]))
            ){
                stack[sp++] = Frame{ node->right, false };
                continue;
            }
        }
        --sp;
        if(deviceAddress >= node->baseAddress){
            const u64 delta = deviceAddress - node->baseAddress;
            if(delta < node->byteSize && node->buffer && node->buffer->tryAddReference()){
                outRetainedBuffer = node->buffer;
                outByteOffset = delta;
                return true;
            }
        }
        if(
            node->left
            && deviceAddress >= node->left->minBaseAddress
            && deviceAddress < node->left->maxEndAddress
            && sp < (sizeof(stack) / sizeof(stack[0]))
        ){
            stack[sp++] = Frame{ node->left, false };
        }
    }
    return false;
}


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

