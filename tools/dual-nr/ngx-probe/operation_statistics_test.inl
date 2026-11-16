void OperationStatisticsTest() {
    namespace trace=twinmeleon::downstream_replay::operation_trace;
    namespace stats=trace::statistics;
    const auto previous=twinmeleon::downstream_replay::route_observer.exchange(nullptr);
    static std::vector<stats::period> reports;reports.clear();
    const auto now=stats::clock::now();
    trace::request(false);stats::configure(false);
    stats::configure(true,[](const stats::period& value){reports.push_back(value);},now);
    const ngx_command_tape::RecordedOperation missing([](auto*){
        trace::unsupported("WriteBufferImmediate");
        throw twinmeleon::downstream_replay::unsupported_operation("WriteBufferImmediate");
    },{},66);
    const ngx_command_tape::RecordedOperation clear([](auto*){
        throw twinmeleon::downstream_replay::unsupported_operation("ClearUnorderedAccessViewFloat");
    },{},50);
    trace::begin_frame(now);
    {trace::batch batch;missing(nullptr);missing(nullptr);clear(nullptr);batch.commit();}
    trace::publish(10,1);
    trace::begin_frame(now);trace::publish(11,2); // Two stages, one source presentation.
    trace::present(now+std::chrono::seconds(1));
    trace::begin_frame(now);missing(nullptr);trace::publish(12,3);
    trace::present(now+std::chrono::milliseconds(9999));
    if(!reports.empty())throw std::runtime_error("Debug period emitted before ten seconds");
    trace::present(now+std::chrono::seconds(10));
    if(reports.size()!=1)throw std::runtime_error("Debug period did not emit at ten seconds");
    const auto& first=reports.front();
    if(first.elapsed_ms!=10000 || first.frames!=3 || first.replayed_frames!=2 || first.missing_frames!=2 ||
        first.failure_frames || first.missing_calls!=4 || first.first_source!=10 || first.last_source!=12 ||
        first.last_serial!=3 || first.missing.size()!=2 || first.missing[0].kind!=66 ||
        first.missing[0].frames!=2 || first.missing[0].calls!=3 || first.missing[1].kind!=50 ||
        first.missing[1].frames!=1 || first.missing[1].calls!=1)
        throw std::runtime_error("Debug period lost frame/call identity or counted duplicate rejection reports");
    if(trace::read().period.frames || !trace::read().operations.empty())
        throw std::runtime_error("Debug statistics enabled closed-panel UI capture");
    trace::present(now+std::chrono::seconds(20));
    if(reports.size()!=2 || reports.back().frames!=1 || reports.back().missing_frames ||
        reports.back().missing_calls || !reports.back().missing.empty())
        throw std::runtime_error("Clean debug period retained previous missing operations");
    trace::begin_frame(now);twinmeleon::downstream_replay::native_only_render_pass=1;
    const ngx_command_tape::RecordedOperation native([](auto*){}, {},15);native(nullptr);
    twinmeleon::downstream_replay::native_only_render_pass=0;
    trace::present(now+std::chrono::seconds(21));
    trace::present(now+std::chrono::seconds(30),"recording \"failed\"\nC:\\test");
    if(reports.size()!=3 || reports.back().missing_frames!=2 || reports.back().failure_frames!=1 ||
        reports.back().missing.size()!=2 || reports.back().missing[0].kind!=15 || reports.back().missing[1].kind!=0)
        throw std::runtime_error("Native-only pass or persistent failure disappeared from debug period");
    std::cout<<stats::json(reports.back())<<std::endl;
    stats::configure(false);trace::begin_frame(now);missing(nullptr);trace::present(now+std::chrono::seconds(50));
    if(reports.size()!=3)throw std::runtime_error("Disabled debug statistics still emitted");
    stats::configure(true,[](const stats::period& value){reports.push_back(value);},now+std::chrono::seconds(50));
    trace::present(now+std::chrono::seconds(59));
    if(reports.size()!=3)throw std::runtime_error("Reenabled debug period retained its old deadline");
    trace::present(now+std::chrono::seconds(60));
    if(reports.size()!=4 || reports.back().frames!=2 || reports.back().missing_frames)
        throw std::runtime_error("Reenabled debug period retained old counters");
    stats::configure(false);twinmeleon::downstream_replay::route_observer.store(previous);
    std::cout<<"{\"operationStatistics\":true,\"tenSecondPeriod\":true,\"panelIndependent\":true,\"frameAndCallCounts\":true,\"rejectionDeduplicated\":true,\"modeReset\":true}"<<std::endl;
}
