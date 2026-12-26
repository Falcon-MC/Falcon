#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// the Molang subset of the feature rules' scatter: numbers, the variables and queries below, query.has_biome_tag,
// math.ceil, math.max, math.random, math.random_integer, arithmetic, comparisons, &&, || and ?:; floats like the game
class FeatureExpression {
public:
    class Context {
    public:
        virtual ~Context() = default;

        // variable.originx/y/z, variable.worldx/y/z, variable.is_legacy
        virtual float variable(const std::string &name) const = 0;

        // query.heightmap, query.above_top_solid and query.noise, each with two arguments
        virtual float query(const std::string &name, float first, float second) const = 0;

        // query.has_biome_tag, for the biome at the position the expression is evaluated at
        virtual bool hasBiomeTag(const std::string &tag) const = 0;

        // the float math.random and math.random_integer draw, in [0, 1)
        virtual float random() const = 0;
    };

    enum class Operation : uint8_t {
        Constant,
        Variable,
        Query,
        BiomeTag,
        Ceil,
        Max,
        Random,
        RandomInteger,
        Negate,
        Not,
        Add,
        Subtract,
        Multiply,
        Divide,
        Less,
        LessOrEqual,
        Greater,
        GreaterOrEqual,
        Equal,
        NotEqual,
        And,
        Or,
        Ternary
    };

    struct Node {
        Operation mOperation = Operation::Constant;
        float mValue = 0.0f;
        // the upper bound of math.random and math.random_integer between two numbers, folded when parsed
        float mSecondValue = 0.0f;
        bool mFolded = false;
        std::string mName;
        int32_t mOperands[3] = {-1, -1, -1};
    };

    // a shared expression for the text, or nullptr when it uses anything outside the subset
    static std::shared_ptr<const FeatureExpression> parse(const std::string &text);

    // as parse(), from a per-thread copy of the cache: no lock and no shared count on the decoration hot path;
    // the expression lives as long as the process
    static const FeatureExpression *find(const std::string &text);

    float evaluate(const Context &context) const;

    bool literal(float &value) const {
        if (mRoot < 0)
            return false;
        const Node &root = mNodes[(std::size_t) mRoot];
        if (root.mOperation == Operation::Constant) {
            value = root.mValue;
            return true;
        }
        if (root.mOperation != Operation::Negate)
            return false;
        const Node &operand = mNodes[(std::size_t) root.mOperands[0]];
        if (operand.mOperation != Operation::Constant)
            return false;
        value = -operand.mValue;
        return true;
    }

private:
    std::vector<Node> mNodes;
    int32_t mRoot = -1;

    float _evaluate(int32_t index, const Context &context) const;

    float _random(const Node &node, const Context &context) const;

    float _randomInteger(const Node &node, const Context &context) const;

    friend class FeatureExpressionParser;
};
