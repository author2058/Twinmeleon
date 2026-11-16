#include "../src/discovery/d3d12_replay_branch_demand.hpp"
#include <stdexcept>
#include <iostream>
using twinmeleon::downstream_replay::branch_demand;
void require(bool value) { if(!value)throw std::runtime_error("Current-source replay demand mismatch"); }
int main() {
    branch_demand demand;
    demand.begin(false);require(demand.mask==3 && demand.first(0) && !demand.last(0) && demand.last(1));
    demand.begin(true);require(!demand.mask);
    demand.early_outputs(2);require(!demand.uses(0) && demand.uses(1) && demand.first(1) && demand.last(1));
    demand.late_outputs(1);require(demand.mask==3 && demand.early==2);
    demand.begin(true);require(!demand.mask && !demand.early); // A prior output never creates current work.
    demand.late_outputs(2);require(demand.mask==2 && !demand.early);
    demand.begin(true);demand.early_outputs(1);require(demand.uses(0) && demand.first(0) && demand.last(0));
    demand.begin(true);demand.early_outputs(2);require(demand.mask==2); // A late->early switch takes effect now.
    demand.begin(true);demand.early_outputs(0);require(!demand.mask);
    demand.begin(false);require(demand.mask==3); // Explicit old-route behavior is retained.
    std::cout<<"currentSource=true firstAndLastExecutingBranch=true noPreviousFrameDependency=true\n";
}
