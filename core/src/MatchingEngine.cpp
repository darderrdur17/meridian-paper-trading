#include <lowlatency/MatchingEngine.hpp>

namespace lowlatency {

// Explicit instantiation of the default template specialization.
template class MatchingEngine<NullStrategy>;

}  // namespace lowlatency
