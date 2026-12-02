/**
 * @file
 * @author Samuel Luptak <luptak@cesnet.cz>
 * @brief Abstraction of DPDK ACL.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <rte_build_config.h>
#ifndef RTE_LIB_ACL
#pragma message "amon::dpdk::filter::Acl unavailable: DPDK was built without the ACL library"
#else

#include <amon-internal/Test.hpp>
#include <amon/amon.hpp>
#include <amon/dpdk/Error.hpp>
#include <amon/dpdk/filter/Acl.hpp>
#include <amon/util/NameGenerator.hpp>
#include <amon/util/numeric.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <rte_acl.h>
#include <rte_byteorder.h>

namespace amon::dpdk::filter {

static void verifyDefs(std::span<const AclFieldDef> fieldDefs)
{
    if (fieldDefs.empty()) {
        throw DpdkError("no ACL field definitions given");
    }

    uint8_t inputAcc = 3; // Starts at 3 so the first 1 byte field is valid
    size_t noOfRteFields = 0;
    uint32_t referenceOffset = fieldDefs[0].offset;

    for (size_t i = 0; i < fieldDefs.size(); i++) {
        const AclFieldDef& fieldDef = fieldDefs[i];

        if (inputAcc == 0) {
            referenceOffset = fieldDef.offset;
        } else if (referenceOffset != fieldDef.offset) {
            throw DpdkError(
                "ACL field {}: offset {} must directly follow the previous field of its 4 byte "
                "group (expected {})",
                i,
                fieldDef.offset,
                referenceOffset);
        }
        referenceOffset += fieldDef.fieldSize;

        noOfRteFields += fieldDef.dataType == AclDataType::IP ? 4 : 1;
        if (noOfRteFields > RTE_ACL_MAX_FIELDS) {
            throw DpdkError(
                "too many ACL fields (max {} rte_acl_field_def fields)",
                RTE_ACL_MAX_FIELDS);
        }

        if (fieldDef.dataType == AclDataType::IP) {
            if (inputAcc != 0) {
                throw DpdkError("ACL field {}: IP field must start at a 4 byte group boundary", i);
            }
            if (fieldDef.fieldSize != sizeof(uint32_t) * 4) {
                throw DpdkError(
                    "ACL field {}: IP field size must be 16, got {}",
                    i,
                    fieldDef.fieldSize);
            }
            continue;
        }

        if (fieldDef.fieldSize != sizeof(uint8_t) && fieldDef.fieldSize != sizeof(uint16_t)
            && fieldDef.fieldSize != sizeof(uint32_t)) {
            throw DpdkError(
                "ACL field {}: field size must be 1, 2 or 4, got {}",
                i,
                fieldDef.fieldSize);
        }

        inputAcc += fieldDef.fieldSize;
        if (inputAcc > 4) {
            throw DpdkError(
                "ACL field {}: field crosses a 4 byte group boundary "
                "(first field must be 1 byte, the rest must form groups of 4 bytes)",
                i);
        }

        if (inputAcc == 4) {
            inputAcc = 0;
        }
    }

    if (inputAcc != 0) {
        throw DpdkError(
            "ACL fields do not fill the last 4 byte group ({} of 4 bytes used)",
            inputAcc);
    }
}

static void handleIPDef(
    std::vector<rte_acl_field_def>& fieldDefs,
    uint32_t offset,
    uint8_t& fieldIndex,
    uint32_t& inputAcc)
{
    for (size_t i = 0; i < 4; i++) {
        inputAcc += sizeof(uint32_t);
        fieldDefs.push_back({
            .type = RTE_ACL_FIELD_TYPE_MASK,
            .size = sizeof(uint32_t),
            .field_index = fieldIndex++,
            .input_index = static_cast<uint8_t>((inputAcc - 1) / 4),
            .offset = amon::util::numeric::safeCast<uint32_t>(offset + (i * 4)),
        });
    }
}

static std::vector<rte_acl_field_def> buildDefs(std::span<const AclFieldDef> fieldDefs)
{
    std::vector<rte_acl_field_def> result;

    uint8_t fieldIndex = 0;
    uint32_t inputAcc = 3; // Starts at 3 because the first field is 1 byte long

    for (const AclFieldDef& fieldDef : fieldDefs) {
        rte_acl_field_def tmpDef {};

        switch (fieldDef.dataType) {
        case AclDataType::IP:
            handleIPDef(result, fieldDef.offset, fieldIndex, inputAcc);
            continue;
        case AclDataType::PREFIX:
            tmpDef.type = RTE_ACL_FIELD_TYPE_MASK;
            break;
        case AclDataType::BITMASK:
            tmpDef.type = RTE_ACL_FIELD_TYPE_BITMASK;
            break;
        case AclDataType::RANGE:
            tmpDef.type = RTE_ACL_FIELD_TYPE_RANGE;
            break;
        }

        inputAcc += fieldDef.fieldSize;

        tmpDef.size = fieldDef.fieldSize;
        tmpDef.offset = fieldDef.offset;
        tmpDef.field_index = fieldIndex++;
        tmpDef.input_index = static_cast<uint8_t>((inputAcc - 1) / 4);

        result.push_back(tmpDef);
    }
    return result;
}

static bool isValidField(const AclRuleInput& ruleField, AclDataType dataType, uint8_t fieldSize)
{
    return amon::match(
        ruleField,
        [&](const AclRuleIP&) { return dataType == AclDataType::IP; },
        [&]<typename T>(const AclRuleRange<T>&) {
            return dataType == AclDataType::RANGE && fieldSize == sizeof(T);
        },
        [&]<typename T>(const AclRulePrefix<T>&) {
            return dataType == AclDataType::PREFIX && fieldSize == sizeof(T);
        },
        [&]<typename T>(const AclRuleBitmask<T>&) {
            return dataType == AclDataType::BITMASK && fieldSize == sizeof(T);
        });
}

static bool isValidValue(const AclRuleInput& ruleField)
{
    return amon::match(
        ruleField,
        [](const AclRuleIP& r) {
            if (r.ip.isIPv4()) {
                return r.prefixLength <= 32;
            }
            return r.prefixLength <= 128;
        },
        []<typename T>(const AclRuleRange<T>& r) { return r.low <= r.high; },
        []<typename T>(const AclRulePrefix<T>& r) { return r.prefixLength <= sizeof(T) * 8; },
        []<typename T>(const AclRuleBitmask<T>&) { return true; });
}

static void verifyRules(std::span<const AclRule> aclRules, std::span<const AclFieldDef> fieldDefs)
{
    if (aclRules.empty()) {
        throw DpdkError("no ACL rules given");
    }

    for (size_t ruleIndex = 0; ruleIndex < aclRules.size(); ruleIndex++) {
        const AclRule& aclRule = aclRules[ruleIndex];

        if (aclRule.userdata == 0) {
            throw DpdkError(
                "ACL rule {}: userdata must not be 0 (reserved for no match)",
                ruleIndex);
        }

        if (aclRule.categoryMask == 0 || (aclRule.categoryMask >> RTE_ACL_MAX_CATEGORIES) != 0) {
            throw DpdkError(
                "ACL rule {}: category mask {:#x} must be non-zero and use only the lowest {} bits",
                ruleIndex,
                aclRule.categoryMask,
                RTE_ACL_MAX_CATEGORIES);
        }

        if (aclRule.priority < static_cast<int64_t>(RTE_ACL_MIN_PRIORITY)
            || aclRule.priority > static_cast<int64_t>(RTE_ACL_MAX_PRIORITY)) {
            throw DpdkError(
                "ACL rule {}: priority {} out of range [{}, {}]",
                ruleIndex,
                aclRule.priority,
                static_cast<int64_t>(RTE_ACL_MIN_PRIORITY),
                static_cast<int64_t>(RTE_ACL_MAX_PRIORITY));
        }

        if (aclRule.fields.size() != fieldDefs.size()) {
            throw DpdkError(
                "ACL rule {}: has {} fields, but {} field definitions are required",
                ruleIndex,
                aclRule.fields.size(),
                fieldDefs.size());
        }

        for (size_t i = 0; i < aclRule.fields.size(); i++) {
            const auto& ruleField = aclRule.fields[i];
            const auto& dataType = fieldDefs[i].dataType;
            const auto& fieldSize = fieldDefs[i].fieldSize;

            if (!isValidField(ruleField, dataType, fieldSize)) {
                throw DpdkError(
                    "ACL rule {}, field {}: value type does not match the field definition",
                    ruleIndex,
                    i);
            }

            if (!isValidValue(ruleField)) {
                throw DpdkError(
                    "ACL rule {}, field {}: value in the field is not valid!",
                    ruleIndex,
                    i);
            }
        }
    }
}

static uint8_t handleIPRule(const AclRuleIP& from, rte_acl_field* to)
{
    // IPv4 is stored as IPv4-mapped IPv6 (::ffff:a.b.c.d), prefix is given relative to IPv4
    const uint32_t prefix = from.ip.isIPv4() ? 96U + from.prefixLength : from.prefixLength;

    for (uint32_t part = 0; part < 4; part++) {
        uint32_t word;
        std::memcpy(&word, from.ip.data() + (part * sizeof(word)), sizeof(word));
        to[part].value.u32 = rte_be_to_cpu_32(word); // network bytes -> host order integer
        to[part].mask_range.u32 = static_cast<uint32_t>(
            std::clamp<int32_t>(int32_t(prefix) - int32_t(part * 32), 0, 32));
    }

    return 4;
}

template <typename T>
static uint8_t addFieldToRule(T value, T maskRange, rte_acl_field* to)
{
    if constexpr (std::is_same_v<T, uint8_t>) {
        to->value.u8 = value;
        to->mask_range.u8 = maskRange;
    } else if constexpr (std::is_same_v<T, uint16_t>) {
        to->value.u16 = value;
        to->mask_range.u16 = maskRange;
    } else if constexpr (std::is_same_v<T, uint32_t>) {
        to->value.u32 = value;
        to->mask_range.u32 = maskRange;
    } else {
        static_assert(false, "Unsupported data type");
    }

    return 1;
}

static std::vector<std::byte> buildRules(std::span<const AclRule> aclRules, size_t noOfFields)
{
    const size_t ruleSize = RTE_ACL_RULE_SZ(noOfFields);
    std::vector<std::byte> result(ruleSize * aclRules.size());

    size_t bufferIndex = 0;
    for (const AclRule& aclRule : aclRules) {
        auto* currentBuffer = reinterpret_cast<rte_acl_rule*>(result.data() + bufferIndex);

        currentBuffer->data.category_mask = aclRule.categoryMask;
        currentBuffer->data.priority = aclRule.priority;
        currentBuffer->data.userdata = aclRule.userdata;

        rte_acl_field* out = currentBuffer->field;
        for (const AclRuleInput& field : aclRule.fields) {
            out += amon::match(
                field,
                [&](const AclRuleIP& r) { return handleIPRule(r, out); },
                [&]<typename T>(const AclRuleRange<T>& r) {
                    return addFieldToRule<T>(r.low, r.high, out);
                },
                [&]<typename T>(const AclRulePrefix<T>& r) {
                    return addFieldToRule<T>(r.value, r.prefixLength, out);
                },
                [&]<typename T>(const AclRuleBitmask<T>& r) {
                    return addFieldToRule<T>(r.value, r.bitmask, out);
                });
        }
        bufferIndex += ruleSize;
    }

    return result;
}

static std::unique_ptr<rte_acl_ctx, decltype(&rte_acl_free)> buildAcl(
    std::span<rte_acl_field_def> builtDefs,
    std::span<std::byte> builtRules,
    uint32_t noOfCategories,
    SocketID socket)
{
    static util::NameGenerator nameGen {"amonDpdkAcl{}"};
    const std::string name {nameGen.next()};

    auto ruleSize = amon::util::numeric::safeCast<uint32_t>(RTE_ACL_RULE_SZ(builtDefs.size()));
    auto noOfRules = amon::util::numeric::safeCast<uint32_t>(builtRules.size() / ruleSize);

    const rte_acl_param prm
        = {.name = name.c_str(),
           .socket_id = socket,
           .rule_size = ruleSize,
           .max_rule_num = noOfRules};

    rte_acl_config cfg {};
    cfg.num_fields = amon::util::numeric::safeCast<uint32_t>(builtDefs.size());
    cfg.num_categories = noOfCategories;
    AMON_REQUIRE(sizeof(cfg.defs) >= builtDefs.size_bytes());
    std::memcpy(cfg.defs, builtDefs.data(), builtDefs.size_bytes());

    std::unique_ptr<rte_acl_ctx, decltype(&rte_acl_free)> acx {rte_acl_create(&prm), rte_acl_free};
    if (acx == nullptr) {
        throw RteErrnoError("rte_acl_create", prm.name);
    }

    int ret = rte_acl_add_rules(
        acx.get(),
        reinterpret_cast<const rte_acl_rule*>(builtRules.data()),
        noOfRules);
    if (ret != 0) {
        throw RteErrnoError(-ret, "rte_acl_add_rules", prm.name, noOfRules);
    }

    ret = rte_acl_build(acx.get(), &cfg);
    if (ret != 0) {
        throw RteErrnoError(-ret, "rte_acl_build", prm.name);
    }

    return acx;
}

static uint32_t cntCategories(std::span<const AclRule> aclRules)
{
    uint32_t usedCategories = 0;

    for (const AclRule& aclRule : aclRules) {
        usedCategories |= aclRule.categoryMask;
    }

    // Each bit of the category mask is a category index, rte_acl_build only considers
    // the lowest num_categories bits, so the count is the highest used bit + 1
    const auto result = static_cast<uint32_t>(std::bit_width(usedCategories));

    if (result <= 1) {
        return 1;
    }

    // rte_acl_classify requires the number of categories to be either 1
    // or a multiple of RTE_ACL_RESULTS_MULTIPLIER
    constexpr auto multiplier = static_cast<uint32_t>(RTE_ACL_RESULTS_MULTIPLIER);
    return (result + multiplier - 1) / multiplier * multiplier;
}

Acl::Acl(std::span<const AclFieldDef> fieldDefs, std::span<const AclRule> aclRules, SocketID socket)
{
    verifyDefs(fieldDefs);
    verifyRules(aclRules, fieldDefs);

    std::vector<rte_acl_field_def> builtDefs = buildDefs(fieldDefs);
    std::vector<std::byte> builtRules = buildRules(aclRules, builtDefs.size());
    m_numCategories = cntCategories(aclRules);

    m_acx = buildAcl(builtDefs, builtRules, m_numCategories, socket);
}

void Acl::classify(std::span<const std::byte*> data, std::span<uint32_t> result) const
{
    if (result.size() < data.size() * m_numCategories) {
        throw DpdkError(
            "ACL classify: result span too small (need {}, got {})",
            data.size() * m_numCategories,
            result.size());
    }

    const int ret = rte_acl_classify(
        m_acx.get(),
        reinterpret_cast<const uint8_t**>(data.data()),
        result.data(),
        amon::util::numeric::safeCast<uint32_t>(data.size()),
        m_numCategories);
    if (ret != 0) {
        throw RteErrnoError(-ret, "rte_acl_classify", data.size(), m_numCategories);
    }
}

uint32_t Acl::numCategories() const
{
    return m_numCategories;
}

#ifdef AMON_ENABLE_TESTS

// NOLINTBEGIN
namespace {

struct TestKey {
    uint8_t proto;
    types::IPAddress srcIp;
    types::IPAddress dstIp;
    uint16_t srcPort;
    uint16_t dstPort;
};

constexpr uint8_t TEST_PROTO_ICMP = 1;
constexpr uint8_t TEST_PROTO_TCP = 6;
constexpr uint8_t TEST_PROTO_UDP = 17;

class AmonDpdkAcl : public testing::Test {
protected:
    static AclRuleIP ip(const std::string& address, uint8_t prefixLength)
    {
        return {.ip = types::IPAddress(address), .prefixLength = prefixLength};
    }

    static AclRuleBitmask8 proto(uint8_t value, uint8_t bitmask = 0xff)
    {
        return {.value = value, .bitmask = bitmask};
    }

    static AclRuleRange16 port(uint16_t low, uint16_t high) { return {.low = low, .high = high}; }

    static TestKey
    key(uint8_t protocol,
        const std::string& src,
        uint16_t srcPort,
        const std::string& dst,
        uint16_t dstPort)
    {
        return {
            .proto = protocol,
            .srcIp = types::IPAddress(src),
            .dstIp = types::IPAddress(dst),
            .srcPort = rte_cpu_to_be_16(srcPort),
            .dstPort = rte_cpu_to_be_16(dstPort),
        };
    }

    static std::vector<uint32_t> classify(const Acl& acl, std::span<const TestKey> keys)
    {
        std::vector<const std::byte*> data;
        data.reserve(keys.size());
        for (const auto& testKey : keys) {
            data.push_back(reinterpret_cast<const std::byte*>(&testKey));
        }

        std::vector<uint32_t> results(keys.size() * acl.numCategories());
        acl.classify(data, results);
        return results;
    }

    AclRule catchAllRule(uint32_t categoryMask, uint32_t userdata) const
    {
        return {
            .categoryMask = categoryMask,
            .priority = 1,
            .userdata = userdata,
            .fields = m_anyFields};
    }

    std::vector<AclRuleInput> anyFieldsWith(size_t index, AclRuleInput value) const
    {
        auto fields = m_anyFields;
        fields[index] = value;
        return fields;
    }

    AclRule catchAllRuleWith(size_t index, AclRuleInput value) const
    {
        return {
            .categoryMask = 0x1,
            .priority = 1,
            .userdata = 1,
            .fields = anyFieldsWith(index, std::move(value))};
    }

    std::vector<AclRuleInput> m_anyFields
        = {proto(0, 0), ip("::", 0), ip("::", 0), port(0, UINT16_MAX), port(0, UINT16_MAX)};

    std::vector<AclFieldDef> m_defs = {
        {AclDataType::BITMASK, 1, offsetof(TestKey, proto)},
        {AclDataType::IP, 16, offsetof(TestKey, srcIp)},
        {AclDataType::IP, 16, offsetof(TestKey, dstIp)},
        {AclDataType::RANGE, 2, offsetof(TestKey, srcPort)},
        {AclDataType::RANGE, 2, offsetof(TestKey, dstPort)},
    };

    std::vector<AclRule> m_rules = {
        {.categoryMask = 0x1,
         .priority = 1,
         .userdata = 1,
         .fields
         = {proto(TEST_PROTO_TCP),
            ip("10.0.0.0", 8),
            ip("::", 0),
            port(0, UINT16_MAX),
            port(0, UINT16_MAX)}},
        {.categoryMask = 0x1,
         .priority = 2,
         .userdata = 2,
         .fields
         = {proto(0, 0), ip("10.1.0.0", 16), ip("::", 0), port(0, UINT16_MAX), port(80, 80)}},
        {.categoryMask = 0x2,
         .priority = 1,
         .userdata = 3,
         .fields
         = {proto(0, 0),
            ip("::", 0),
            ip("2001:db8::", 32),
            port(0, UINT16_MAX),
            port(0, UINT16_MAX)}},
        {.categoryMask = 0x2,
         .priority = 2,
         .userdata = 4,
         .fields
         = {proto(TEST_PROTO_UDP),
            ip("0.0.0.0", 0),
            ip("::", 0),
            port(0, UINT16_MAX),
            port(53, 53)}},
    };
};

} // namespace
// NOLINTEND

TEST_F(AmonDpdkAcl, AclFieldDefFromMemberPointer)
{
    // same fields as m_defs, size and offset deduced from the members
    const std::vector<AclFieldDef> defs = {
        {&TestKey::proto, AclDataType::BITMASK},
        {&TestKey::srcIp, AclDataType::IP},
        {&TestKey::dstIp, AclDataType::IP},
        {&TestKey::srcPort, AclDataType::RANGE},
        {&TestKey::dstPort, AclDataType::RANGE},
    };

    ASSERT_EQ(defs.size(), m_defs.size());
    for (size_t i = 0; i < defs.size(); i++) {
        SCOPED_TRACE(i);
        EXPECT_EQ(defs[i].dataType, m_defs[i].dataType);
        EXPECT_EQ(defs[i].fieldSize, m_defs[i].fieldSize);
        EXPECT_EQ(defs[i].offset, m_defs[i].offset);
    }
    EXPECT_NO_THROW(verifyDefs(defs));

    // members after padding inserted by the compiler
    struct PaddedKey {
        uint8_t proto;
        uint32_t value; // aligned to offset 4
        uint8_t flags;
        uint16_t port; // aligned to offset 10
    };
    const AclFieldDef value {&PaddedKey::value, AclDataType::PREFIX};
    EXPECT_EQ(value.dataType, AclDataType::PREFIX);
    EXPECT_EQ(value.fieldSize, sizeof(uint32_t));
    EXPECT_EQ(value.offset, offsetof(PaddedKey, value));

    const AclFieldDef port {&PaddedKey::port, AclDataType::RANGE};
    EXPECT_EQ(port.fieldSize, sizeof(uint16_t));
    EXPECT_EQ(port.offset, offsetof(PaddedKey, port));
}

TEST_F(AmonDpdkAcl, AclVerifyDefsInvalidLayouts)
{
    using T = AclDataType;
    const std::vector<std::pair<std::string, std::vector<AclFieldDef>>> cases = {
        {"empty", {}},
        {"first field 4 bytes", {{T::PREFIX, 4, 0}}},
        {"field size 3", {{T::PREFIX, 1, 0}, {T::RANGE, 3, 1}}},
        {"last group not filled", {{T::PREFIX, 1, 0}, {T::RANGE, 2, 1}}},
        {"field crosses group", {{T::PREFIX, 1, 0}, {T::RANGE, 2, 1}, {T::RANGE, 4, 3}}},
        {"IP not on group boundary", {{T::PREFIX, 1, 0}, {T::RANGE, 2, 1}, {T::IP, 16, 3}}},
        {"IP size not 16", {{T::PREFIX, 1, 0}, {T::IP, 4, 1}}},
        {"field not right after the previous one in its group",
         {{T::BITMASK, 1, 0}, {T::RANGE, 2, 10}, {T::RANGE, 2, 20}}},
    };

    EXPECT_NO_THROW(verifyDefs(m_defs));

    for (auto [name, defs] : cases) {
        SCOPED_TRACE(name);
        EXPECT_THROW(verifyDefs(defs), DpdkError);
    }
}

TEST_F(AmonDpdkAcl, AclVerifyDefsValidOffsets)
{
    using T = AclDataType;
    const std::vector<std::pair<std::string, std::vector<AclFieldDef>>> cases = {
        // fields of one group directly follow each other
        {"contiguous group", {{T::BITMASK, 1, 0}, {T::RANGE, 2, 10}, {T::RANGE, 2, 12}}},
        // groups themselves can be anywhere in the key and in any order
        {"groups at arbitrary offsets",
         {{T::BITMASK, 1, 40},
          {T::IP, 16, 100},
          {T::PREFIX, 4, 4},
          {T::RANGE, 2, 20},
          {T::RANGE, 2, 22}}},
    };

    for (auto [name, defs] : cases) {
        SCOPED_TRACE(name);
        EXPECT_NO_THROW(verifyDefs(defs));
    }
}

TEST_F(AmonDpdkAcl, AclVerifyDefsMaxFields)
{
    // 1 + 15 IP (4 each) + 3 PREFIX = 64 rte_acl fields -> OK
    std::vector<AclFieldDef> defs = {{AclDataType::BITMASK, 1, 0}};
    uint32_t offset = 1;
    for (int i = 0; i < 15; i++, offset += 16) {
        defs.push_back({AclDataType::IP, 16, offset});
    }
    for (int i = 0; i < 3; i++, offset += 4) {
        defs.push_back({AclDataType::PREFIX, 4, offset});
    }
    EXPECT_NO_THROW(verifyDefs(defs));

    // 65 -> too many
    defs.push_back({AclDataType::PREFIX, 4, offset});
    EXPECT_THROW(verifyDefs(defs), DpdkError);
}

TEST_F(AmonDpdkAcl, AclVerifyRulesInvalid)
{
    const std::vector<std::pair<std::string, AclRule>> cases = {
        {"userdata 0", {.categoryMask = 0x1, .priority = 1, .userdata = 0, .fields = m_anyFields}},
        {"category mask 0",
         {.categoryMask = 0, .priority = 1, .userdata = 1, .fields = m_anyFields}},
        {"category above 16",
         {.categoryMask = 1U << 16, .priority = 1, .userdata = 1, .fields = m_anyFields}},
        {"priority 0", {.categoryMask = 0x1, .priority = 0, .userdata = 1, .fields = m_anyFields}},
        {"priority above max",
         {.categoryMask = 0x1,
          .priority = static_cast<int32_t>(RTE_ACL_MAX_PRIORITY) + 1,
          .userdata = 1,
          .fields = m_anyFields}},
        {"missing field",
         {.categoryMask = 0x1,
          .priority = 1,
          .userdata = 1,
          .fields = {m_anyFields.begin(), m_anyFields.end() - 1}}},
        {"type mismatch",
         {.categoryMask = 0x1,
          .priority = 1,
          .userdata = 1,
          .fields = anyFieldsWith(0, AclRulePrefix8 {.value = 0, .prefixLength = 0})}},
        {"size mismatch",
         {.categoryMask = 0x1,
          .priority = 1,
          .userdata = 1,
          .fields = anyFieldsWith(3, AclRuleRange32 {.low = 0, .high = 1})}},
        {"mask instead of IP",
         {.categoryMask = 0x1,
          .priority = 1,
          .userdata = 1,
          .fields = anyFieldsWith(1, AclRulePrefix32 {.value = 0, .prefixLength = 0})}}};

    std::vector<AclRule> valid = {catchAllRule(0x1, 1)};
    EXPECT_NO_THROW(verifyRules(valid, m_defs));

    for (const auto& [name, rule] : cases) {
        SCOPED_TRACE(name);
        std::vector<AclRule> rules = {rule};
        EXPECT_THROW(verifyRules(rules, m_defs), DpdkError);
    }
}

TEST_F(AmonDpdkAcl, AclVerifyRulesEmpty)
{
    EXPECT_THROW(verifyRules({}, m_defs), DpdkError);
}

TEST_F(AmonDpdkAcl, AclVerifyRulesIPPrefix)
{
    // srcIp (field 1) set to the given address, everything else matches any value
    const auto rules = [this](const std::string& address, uint8_t prefixLength) {
        return std::vector<AclRule> {catchAllRuleWith(1, ip(address, prefixLength))};
    };

    // IPv4 prefix is relative to the IPv4 address, IPv6 to the whole address
    EXPECT_NO_THROW(verifyRules(rules("10.0.0.1", 32), m_defs));
    EXPECT_NO_THROW(verifyRules(rules("2001:db8::1", 128), m_defs));
    EXPECT_THROW(verifyRules(rules("10.0.0.0", 33), m_defs), DpdkError);
    EXPECT_THROW(verifyRules(rules("2001:db8::", 129), m_defs), DpdkError);
}

TEST_F(AmonDpdkAcl, AclVerifyRulesRange)
{
    // srcPort (field 3) set to the given range, everything else matches any value
    const auto rules = [this](uint16_t low, uint16_t high) {
        return std::vector<AclRule> {catchAllRuleWith(3, port(low, high))};
    };

    EXPECT_NO_THROW(verifyRules(rules(80, 80), m_defs));
    EXPECT_NO_THROW(verifyRules(rules(0, UINT16_MAX), m_defs));
    EXPECT_THROW(verifyRules(rules(10, 5), m_defs), DpdkError);
}

TEST_F(AmonDpdkAcl, AclVerifyRulesMaskPrefix)
{
    const std::vector<AclFieldDef> defs = {
        {AclDataType::PREFIX, 1, 0},
        {AclDataType::PREFIX, 4, 4},
    };
    const auto rules = [](uint8_t prefix8, uint32_t prefix32) {
        return std::vector<AclRule> {
            {.categoryMask = 0x1,
             .priority = 1,
             .userdata = 1,
             .fields
             = {AclRulePrefix8 {.value = 0, .prefixLength = prefix8},
                AclRulePrefix32 {.value = 0, .prefixLength = prefix32}}}};
    };

    // prefix may be at most the field width in bits
    EXPECT_NO_THROW(verifyRules(rules(8, 32), defs));
    EXPECT_NO_THROW(verifyRules(rules(0, 0), defs));
    EXPECT_THROW(verifyRules(rules(9, 32), defs), DpdkError);
    EXPECT_THROW(verifyRules(rules(8, 33), defs), DpdkError);
}

TEST_F(AmonDpdkAcl, AclBuildDefsExpandsIPToFourMaskFields)
{
    const auto built = buildDefs(m_defs);

    // proto + 4 (srcIp) + 4 (dstIp) + 2 ports
    ASSERT_EQ(built.size(), 11U);

    EXPECT_EQ(built[0].type, RTE_ACL_FIELD_TYPE_BITMASK);
    EXPECT_EQ(built[0].input_index, 0);

    for (uint32_t part = 0; part < 4; part++) {
        SCOPED_TRACE(part);
        EXPECT_EQ(built[1 + part].type, RTE_ACL_FIELD_TYPE_MASK);
        EXPECT_EQ(built[1 + part].size, 4);
        EXPECT_EQ(built[1 + part].offset, offsetof(TestKey, srcIp) + (part * 4));
        EXPECT_EQ(built[1 + part].input_index, 1 + part);
        EXPECT_EQ(built[5 + part].offset, offsetof(TestKey, dstIp) + (part * 4));
        EXPECT_EQ(built[5 + part].input_index, 5 + part);
    }

    // both ports share one 4 byte input group
    EXPECT_EQ(built[9].type, RTE_ACL_FIELD_TYPE_RANGE);
    EXPECT_EQ(built[9].input_index, 9);
    EXPECT_EQ(built[10].input_index, 9);

    for (size_t i = 0; i < built.size(); i++) {
        EXPECT_EQ(built[i].field_index, i);
    }
}

TEST_F(AmonDpdkAcl, AclBuildRulesLayout)
{
    const size_t noOfFields = buildDefs(m_defs).size();
    const size_t ruleSize = RTE_ACL_RULE_SZ(noOfFields);

    const auto buffer = buildRules(m_rules, noOfFields);
    ASSERT_EQ(buffer.size(), ruleSize * m_rules.size());

    // rule 1: any proto, 10.1.0.0/16, ::/0, any port, port 80
    const auto* rule = reinterpret_cast<const rte_acl_rule*>(buffer.data() + ruleSize);
    EXPECT_EQ(rule->data.category_mask, 0x1U);
    EXPECT_EQ(rule->data.priority, 2);
    EXPECT_EQ(rule->data.userdata, 2U);

    // field[1..4] = srcIp as ::ffff:10.1.0.0, IPv4 prefix 16 -> 32, 32, 32, 16
    EXPECT_EQ(rule->field[3].value.u32, 0x0000ffffU);
    EXPECT_EQ(rule->field[3].mask_range.u32, 32U);
    EXPECT_EQ(rule->field[4].value.u32, 0x0a010000U);
    EXPECT_EQ(rule->field[4].mask_range.u32, 16U);

    // field[9] = srcPort, field[10] = dstPort, RANGE: value = low, mask_range = high
    EXPECT_EQ(rule->field[9].value.u16, 0);
    EXPECT_EQ(rule->field[9].mask_range.u16, UINT16_MAX);
    EXPECT_EQ(rule->field[10].value.u16, 80);
    EXPECT_EQ(rule->field[10].mask_range.u16, 80);
}

TEST_F(AmonDpdkAcl, AclCntCategories)
{
    const std::vector<std::pair<std::vector<uint32_t>, uint32_t>> cases = {
        {{}, 1},
        {{0b1}, 1},
        {{0b10}, 4},
        {{0b1, 0b10}, 4},
        {{0b1000}, 4},
        {{0b1'0000}, 8},
        {{0x8000}, 16},
    };

    for (const auto& [masks, expected] : cases) {
        std::vector<AclRule> rules;
        for (const uint32_t mask : masks) {
            rules.push_back(catchAllRule(mask, 1));
        }
        SCOPED_TRACE(masks.empty() ? 0 : masks.back());
        EXPECT_EQ(cntCategories(rules), expected);
    }
}

TEST_F(AmonDpdkAcl, AclClassify)
{
    const Acl acl(m_defs, m_rules, SocketID::ANY);

    const uint32_t categories = acl.numCategories();
    ASSERT_EQ(categories, 4U); // categories 0 and 1 rounded up to RTE_ACL_RESULTS_MULTIPLIER

    struct Case {
        std::string name;
        TestKey key;
        std::array<uint32_t, 2> expected; // userdata for category 0 and 1
    };
    const std::vector<Case> cases = {
        {.name = "tcp from 10/8",
         .key = key(TEST_PROTO_TCP, "10.2.3.4", 1000, "192.168.0.1", 443),
         .expected = {1, 0}},
        {.name = "higher priority wins",
         .key = key(TEST_PROTO_TCP, "10.1.2.3", 1000, "1.1.1.1", 80),
         .expected = {2, 0}},
        {.name = "udp to port 53",
         .key = key(TEST_PROTO_UDP, "8.8.8.8", 1000, "1.1.1.1", 53),
         .expected = {0, 4}},
        {.name = "tcp to port 53 does not match udp rule",
         .key = key(TEST_PROTO_TCP, "8.8.8.8", 1000, "1.1.1.1", 53),
         .expected = {0, 0}},
        {.name = "ipv6 prefix, ipv4 rule does not match ipv6",
         .key = key(TEST_PROTO_TCP, "2001:db8::1", 1000, "2001:db8::2", 22),
         .expected = {0, 3}},
        {.name = "0.0.0.0/0 does not match ipv6",
         .key = key(TEST_PROTO_UDP, "2001:db9::1", 1000, "1.1.1.1", 53),
         .expected = {0, 0}},
        {.name = "no match",
         .key = key(TEST_PROTO_ICMP, "172.16.0.1", 0, "172.16.0.2", 0),
         .expected = {0, 0}},
    };

    std::vector<TestKey> keys;
    for (const auto& testCase : cases) {
        keys.push_back(testCase.key);
    }
    const auto results = classify(acl, keys);
    ASSERT_EQ(results.size(), cases.size() * categories);

    for (size_t i = 0; i < cases.size(); i++) {
        SCOPED_TRACE(cases[i].name);
        EXPECT_EQ(results[(i * categories) + 0], cases[i].expected[0]);
        EXPECT_EQ(results[(i * categories) + 1], cases[i].expected[1]);
        EXPECT_EQ(results[(i * categories) + 2], 0U); // unused categories
        EXPECT_EQ(results[(i * categories) + 3], 0U);
    }
}

TEST_F(AmonDpdkAcl, AclMultipleInstancesAreIndependent)
{
    std::vector<AclRule> otherRules = {catchAllRule(0x1, 9)};

    const Acl acl(m_defs, m_rules, SocketID::ANY);
    const Acl otherAcl(m_defs, otherRules, SocketID::ANY);

    const std::array<TestKey, 1> keys = {key(TEST_PROTO_ICMP, "172.16.0.1", 0, "172.16.0.2", 0)};
    EXPECT_EQ(classify(acl, keys)[0], 0U);
    EXPECT_EQ(classify(otherAcl, keys)[0], 9U);
}

#endif // AMON_ENABLE_TESTS

} // namespace amon::dpdk::filter

#endif // RTE_LIB_ACL
