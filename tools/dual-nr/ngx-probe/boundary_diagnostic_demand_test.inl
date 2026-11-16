namespace boundary_diagnostic_demand_test {
inline unsigned reports=0;
inline std::string fields;
inline void Report(const char* event,const std::string& text){
    if(std::string_view(event)!="boundary_state")throw std::runtime_error("Unexpected diagnostic event");
    ++reports;fields=text;
}
}
void BoundaryDiagnosticDemandTest(){
    using resource_state_storage_test::Require;
    // This fixture owns its process. Enable only the existing aggregate counters.
    SetEnvironmentVariableW(L"TWINMELEON_NGX_COST_PROBE",L"1");
    Require(ngx_cost::Enabled(),"Aggregate counter fixture not enabled");
    resource_state_storage_test::Resource native;
    auto* resource=reinterpret_cast<ID3D12Resource*>(&native);
    continuation::Segment segment;segment.evaluation=77;segment.inputs[0]=resource;
    auto previous_states=std::move(continuation::submitted_states);
    const auto previous_report=continuation::report;
    const auto previous_detailed=twmn_diagnostics::detailed,previous_available=twmn_diagnostics::trace_available;
    const auto previous_level=twinmeleon::logging::CurrentLevel();
    auto* previous_budget=twmn_diagnostics::budget.state;
    twmn_diagnostics::TraceState budget;
    struct Restore {
        std::map<std::pair<ID3D12Resource*,UINT>,D3D12_RESOURCE_STATES>& states;
        continuation::Report report;bool detailed,available;twinmeleon::logging::Level level;twmn_diagnostics::TraceState* budget;
        ~Restore(){continuation::submitted_states=std::move(states);continuation::report=report;
            twmn_diagnostics::detailed=detailed;twmn_diagnostics::trace_available=available;
            twmn_diagnostics::budget.state=budget;twinmeleon::logging::SetLevel(level);}
    } restore{previous_states,previous_report,previous_detailed,previous_available,previous_level,previous_budget};
    continuation::submitted_states.clear();
    continuation::submitted_states[{resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES}]=D3D12_RESOURCE_STATE_COPY_SOURCE;
    continuation::report=boundary_diagnostic_demand_test::Report;
    twmn_diagnostics::budget.state=&budget;twmn_diagnostics::trace_available=true;twmn_diagnostics::detailed=false;
    twinmeleon::logging::SetLevel(twinmeleon::logging::Level::trace);
    const auto adds=native.adds;
    for(unsigned i=0;i<10000;++i)continuation::ReportBoundaryStates(segment);
    Require(!boundary_diagnostic_demand_test::reports && native.adds==adds &&
        !ngx_source_consumption::totals[ngx_source_consumption::diagnostic_reads].load(),"Disabled diagnostic still prepared resource snapshots");
    twmn_diagnostics::detailed=true;continuation::ReportBoundaryStates(segment);
    Require(boundary_diagnostic_demand_test::reports==1 && native.adds==adds+1 &&
        ngx_source_consumption::totals[ngx_source_consumption::diagnostic_reads].load()==1,"Enabled diagnostic did not query its snapshot");
    const auto& fields=boundary_diagnostic_demand_test::fields;
    Require(fields.find("\"evaluation\":77")!=std::string::npos && fields.find("\"input\":0")!=std::string::npos &&
        fields.find("\"state\":"+std::to_string(D3D12_RESOURCE_STATE_COPY_SOURCE))!=std::string::npos,"Enabled diagnostic lost its event fields");
    budget.stopped=1;continuation::ReportBoundaryStates(segment);
    Require(boundary_diagnostic_demand_test::reports==1 && native.adds==adds+1,"Exhausted trace still prepared a snapshot");
    segment.inputs[0].Reset();Require(native.references==1,"Diagnostic snapshot leaked ownership");
    std::cout<<"{\"boundaryDiagnosticDemand\":true,\"disabledCalls\":10000,\"disabledSnapshotQueries\":0,\"enabledEventPreserved\":true,\"exhaustedBudgetQueries\":0}\n";
}
