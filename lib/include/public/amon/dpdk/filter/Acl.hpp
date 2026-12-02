/**
 * @file
 * @author Samuel Luptak <luptak@cesnet.cz>
 * @brief Abstraction of DPDK ACL.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Provides a class that abstracts DPDK ACL.
 *
 * @code{.cpp}
 * // Data structure with packet values
 * // (MUST be filled with values in network byte order)
 * struct Key {
 *     uint8_t proto;
 *     types::IPAddress srcIp;
 *     types::IPAddress dstIp;
 *     uint16_t srcPort;
 *     uint16_t dstPort;
 * };
 *
 * std::vector<AclFieldDef> fields = {
 *     {&Key::proto, AclDataType::BITMASK},
 *     {&Key::srcIp, AclDataType::IP},
 *     {&Key::dstIp, AclDataType::IP},
 *     {&Key::srcPort, AclDataType::RANGE},
 *     {&Key::dstPort, AclDataType::RANGE},
 * };
 *
 * std::vector<AclRule> rules = {
 *     {
 *         .categoryMask = 0x1,
 *         .priority = 1,
 *         .userdata = 1, // <- rule identification
 *         .fields = {
 *             // Match UDP traffic (protocol 17) from 10.0.0.0/16
 *             AclRuleBitmask8(17, 0xFF),
 *             AclRuleIP(types::IPAddress("10.0.0.0"), 16),
 *             AclRuleIP(types::IPAddress("0.0.0.0"), 0),
 *             AclRuleRange16(0, UINT16_MAX),
 *             AclRuleRange16(0, UINT16_MAX),
 *         },
 *     },
 *     {
 *         .categoryMask = 0x1,
 *         .priority = 2,
 *         .userdata = 2, // <- rule identification
 *         .fields = {
 *             // Match ANY traffic from 10.1.0.0/16 to destination port 80
 *             AclRuleBitmask8(0, 0),
 *             AclRuleIP(types::IPAddress("10.1.0.0"), 16),
 *             AclRuleIP(types::IPAddress("0.0.0.0"), 0),
 *             AclRuleRange16(0, UINT16_MAX),
 *             AclRuleRange16(80, 80),
 *         },
 *     },
 * };
 *
 * Acl classifier {fields, rules, SocketID::ANY};
 * // classifier.numCategories() == 1
 * @endcode
 *
 * Later you can repeatedly use the classifier:
 * @code{.cpp}
 * // Pointers to the keys cast to std::byte pointers.
 * std::vector<const std::byte*> entries = {...};
 * // Results MUST hold at least entries.size() * classifier.numCategories() values.
 * std::vector<uint32_t> results(entries.size() * classifier.numCategories());
 *
 * classifier.classify(entries, results);
 *
 * for (size_t i = 0; i < entries.size(); ++i) {
 *     uint32_t userdata = results[i]; // one category, so one result per key
 *     // userdata == 0 -> no match
 *     // userdata == 1 -> UDP traffic (protocol 17) from 10.0.0.0/16
 *     // userdata == 2 -> ANY traffic from 10.1.0.0/16 to destination port 80
 * }
 * @endcode
 */

#pragma once

#include <rte_build_config.h>
#ifdef RTE_LIB_ACL

#include <amon/dpdk/SocketID.hpp>
#include <amon/types/IPAddress.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

#include <rte_acl.h>

namespace amon::dpdk::filter {

/**
 * @brief Rule value of an IP field (AclDataType::IP).
 *
 * The address is matched by prefix. For an IPv4 address the prefix length is relative to the IPv4
 * address (0 - 32), an IPv4 rule never matches an IPv6 address. Use "::" with prefix length 0 to
 * match any IPv4 or IPv6 address.
 */
struct AclRuleIP {
    /// IP address to match.
    types::IPAddress ip;
    /// Number of leading bits of the address to match.
    uint8_t prefixLength;
};

/**
 * @brief Rule value of a range field (AclDataType::RANGE), matches values in [low, high].
 * @tparam T Unsigned integer type of the field (uint8_t, uint16_t or uint32_t).
 */
template <typename T>
struct AclRuleRange {
    /// Lowest matching value (inclusive), in host byte order.
    T low;
    /// Highest matching value (inclusive), in host byte order.
    T high;
};
/// Range rule value of a 1 byte field.
using AclRuleRange8 = AclRuleRange<uint8_t>;
/// Range rule value of a 2 byte field.
using AclRuleRange16 = AclRuleRange<uint16_t>;
/// Range rule value of a 4 byte field.
using AclRuleRange32 = AclRuleRange<uint32_t>;

/**
 * @brief Rule value of a prefix field (AclDataType::PREFIX), matches the leading prefixLength bits.
 * @tparam T Unsigned integer type of the field (uint8_t, uint16_t or uint32_t).
 *
 * This corresponds to RTE_ACL_FIELD_TYPE_MASK in DPDK ACL.
 */
template <typename T>
struct AclRulePrefix {
    /// Value to match, in host byte order.
    T value;
    /// Number of leading bits of the value to match (0 to 8 * sizeof(T)).
    T prefixLength;
};
/// Prefix rule value of a 1 byte field.
using AclRulePrefix8 = AclRulePrefix<uint8_t>;
/// Prefix rule value of a 2 byte field.
using AclRulePrefix16 = AclRulePrefix<uint16_t>;
/// Prefix rule value of a 4 byte field.
using AclRulePrefix32 = AclRulePrefix<uint32_t>;

/**
 * @brief Rule value of a bitmask field (AclDataType::BITMASK), matches (input & bitmask) == value.
 * @tparam T Unsigned integer type of the field (uint8_t, uint16_t or uint32_t).
 */
template <typename T>
struct AclRuleBitmask {
    /// Value to match, in host byte order.
    T value;
    /// Bits of the input that are compared with the value.
    T bitmask;
};
/// Bitmask rule value of a 1 byte field.
using AclRuleBitmask8 = AclRuleBitmask<uint8_t>;
/// Bitmask rule value of a 2 byte field.
using AclRuleBitmask16 = AclRuleBitmask<uint16_t>;
/// Bitmask rule value of a 4 byte field.
using AclRuleBitmask32 = AclRuleBitmask<uint32_t>;

/**
 * @brief Value of a single rule field.
 *
 * The alternative must match the type and size of the corresponding AclFieldDef.
 */
using AclRuleInput = std::variant<
    AclRuleIP,
    AclRuleRange8,
    AclRuleRange16,
    AclRuleRange32,
    AclRulePrefix8,
    AclRulePrefix16,
    AclRulePrefix32,
    AclRuleBitmask8,
    AclRuleBitmask16,
    AclRuleBitmask32>;

/**
 * @brief A single ACL rule.
 */
struct AclRule {
    /// Categories the rule belongs to, bit N is category N (max RTE_ACL_MAX_CATEGORIES).
    uint32_t categoryMask;
    /// Rule priority, if more rules match in one category the highest priority wins.
    int32_t priority;
    /// Value returned by Acl::classify() on match, must not be 0 (0 means no match).
    uint32_t userdata;
    /// Values of the fields, one for each AclFieldDef in the same order.
    std::vector<AclRuleInput> fields;
};

/**
 * @brief Type of an ACL field.
 *
 * PREFIX corresponds to RTE_ACL_FIELD_TYPE_MASK and is
 * renamed because of the confusing naming in DPDK.
 */
enum class AclDataType {
    IP, ///< IPv4 or IPv6 address (IPAddress, 16 bytes), matched by prefix.
    RANGE, ///< Integer matched by an inclusive range.
    PREFIX, ///< Integer matched by prefix length.
    BITMASK, ///< Integer matched by a bitmask.
};

/**
 * @brief Definition of a single field of the classified key.
 *
 * Layout requirements of the fields (given by DPDK):
 * - the first field must be 1 byte long,
 * - the rest of the fields must form groups of 4 consecutive bytes (including the last one),
 * - an IP field is 16 bytes long and must start at the beginning of a group.
 *
 * The key data are expected in network byte order.
 *
 * The structure can be constructed either directly with type, size and offset
 * or with a pointer to member constructor that deduces size and offset.
 */
struct AclFieldDef {
    /// How rules match the field (PREFIX, RANGE, BITMASK, IP).
    AclDataType dataType;
    /// Size of the field in bytes (1, 2 or 4, 16 for AclDataType::IP).
    uint8_t fieldSize;
    /// Offset of the field from the start of the key.
    uint32_t offset;

    /**
     * @brief Create the definition of a field with an explicit size and offset.
     *
     * Use it when the key is not described by a C++ structure (e.g. raw packet data at
     * fixed offsets). Otherwise prefer the constructor taking a pointer to member, which
     * computes the size and offset itself.
     *
     * The values are not checked here, the Acl constructor checks the layout requirements.
     *
     * @param type How rules match the field (PREFIX, RANGE, BITMASK, IP).
     * @param size Size of the field in bytes (1, 2 or 4, 16 for AclDataType::IP).
     * @param off Offset of the field from the start of the key
     */
    AclFieldDef(AclDataType type, uint8_t size, uint32_t off)
        : dataType(type)
        , fieldSize(size)
        , offset(off)
    {
    }

    /**
     * @brief Create the definition of a field using pointer to member to the key structure.
     *
     * @tparam C Key structure type, must be standard layout and default constructible.
     * @tparam M Type of the member.
     * @param member Pointer to the member of the key structure, e.g. `&Key::srcIp`.
     * @param type How rules match the field (PREFIX, RANGE, BITMASK, IP).
     */
    template <typename C, typename M>
        requires std::is_standard_layout_v<C> && std::is_default_constructible_v<C>
    AclFieldDef(M C::* member, AclDataType type)
        : dataType(type)
        , fieldSize(sizeof(M))
    {
        const C dummy {};
        const auto* base = reinterpret_cast<const char*>(std::addressof(dummy));
        const auto* field = reinterpret_cast<const char*>(std::addressof(dummy.*member));
        offset = static_cast<uint32_t>(field - base);
    }
};

/**
 * @brief Packet classifier built on top of the DPDK ACL library.
 *
 * Classifies keys (e.g. parsed packet headers) against a set of rules. Every key is matched in
 * each category independently, the result for a category is the userdata of the matching rule
 * with the highest priority, or 0 if no rule matches.
 */
class Acl {
public:
    /**
     * @brief Validate the definitions and rules and build the ACL.
     * @param fieldDefs Definitions of the key fields.
     * @param aclRules Rules to classify with.
     * @param socket NUMA socket to allocate the ACL on.
     * @throws DpdkError If the definitions or rules are not valid.
     * @throws RteErrnoError If creating or building the DPDK ACL fails.
     */
    Acl(std::span<const AclFieldDef> fieldDefs, std::span<const AclRule> aclRules, SocketID socket);

    /**
     * @brief Classify a batch of keys.
     *
     * The result of key i in category c is stored at result[i * categories + c], where categories
     * is numCategories().
     *
     * @param data Pointers to the keys to classify.
     * @param result Output buffer, must hold at least data.size() * numCategories() values.
     * @throws DpdkError If the result buffer is too small.
     * @throws RteErrnoError If the DPDK classification fails.
     */
    void classify(std::span<const std::byte*> data, std::span<uint32_t> result) const;

    /**
     * @brief Get the number of categories, i.e. the number of results per classified key.
     *
     * It is the highest category used by the rules + 1, rounded up to 1 or a multiple of
     * RTE_ACL_RESULTS_MULTIPLIER as required by rte_acl_classify().
     *
     * @return Number of categories.
     */
    uint32_t numCategories() const;

private:
    std::unique_ptr<rte_acl_ctx, decltype(&rte_acl_free)> m_acx {nullptr, rte_acl_free};
    uint32_t m_numCategories;
};

} // namespace amon::dpdk::filter

#endif // RTE_LIB_ACL
