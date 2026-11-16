#include "../src/input/software_cursor_visibility.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
void require(bool value, const char *message)
{
    if (!value) { std::cerr << message << '\n'; std::exit(EXIT_FAILURE); }
}
}

void run_software_cursor_visibility_tests()
{
    using twinmeleon::system_cursor_visibility;
    const HCURSOR image = reinterpret_cast<HCURSOR>(1);
    twinmeleon::software_cursor_control control;
    std::vector<DWORD> errors;
    unsigned queries = 0;
    system_cursor_visibility cursor{true, CURSOR_SHOWING, image, 0};
    const auto query = [&] { ++queries; return cursor; };
    const auto report = [&](DWORD error) { errors.push_back(error); };
    const auto resolve = [&] { return control.resolve(true, true, query, report); };

    require(!resolve(), "A visible system cursor produced a second software cursor.");
    cursor.flags = 0;
    require(resolve(), "A hidden system cursor did not receive a requested software cursor.");
    cursor = {true, CURSOR_SHOWING, nullptr, 0};
    require(resolve(), "A null system cursor image was treated as visible.");
    cursor = {true, CURSOR_SUPPRESSED, image, 0};
    require(!resolve(), "Touch/pen suppression was replaced with a software arrow.");
    cursor.flags |= CURSOR_SHOWING;
    require(!resolve(), "Suppression lost priority to the showing flag.");

    const auto before = queries;
    require(!control.resolve(false, true, query, report) &&
        !control.resolve(true, false, query, report) && queries == before,
        "A closed/inactive overlay queried or drew an unrequested cursor.");
    cursor = {false, 0, nullptr, ERROR_ACCESS_DENIED};
    require(!resolve() && !resolve() && errors == std::vector<DWORD>{ERROR_ACCESS_DENIED},
        "A failed visibility query drew a cursor or flooded identical errors.");
    cursor.error = ERROR_INVALID_HANDLE;
    require(!resolve() && errors.size() == 2 && errors.back() == ERROR_INVALID_HANDLE,
        "A different visibility failure was not reported.");
    cursor = {true, 0, image, 0};
    require(resolve(), "A valid hidden observation did not recover after a query failure.");
    cursor = {false, 0, nullptr, 0};
    require(!resolve() && errors.size() == 3 && errors.back() == 0,
        "An API failure with zero extended error was mistaken for success.");
    const HCURSOR hand=reinterpret_cast<HCURSOR>(2),other=reinterpret_cast<HCURSOR>(3);
    twinmeleon::software_cursor_control link;
    std::vector<HCURSOR> images;
    const auto set_image=[&](HCURSOR next){images.push_back(next);cursor.image=next;};
    cursor={true,CURSOR_SHOWING,image,0};
    require(!link.resolve(true,true,query,report,hand,set_image) && images==std::vector<HCURSOR>{hand},
        "A visible native cursor did not adopt the requested link shape.");
    require(!link.resolve(true,true,query,report,nullptr,set_image) && images.back()==image,
        "Leaving a link did not restore the previous native cursor.");
    link.resolve(true,true,query,report,hand,set_image);cursor.image=other;
    const auto replaced=images.size();link.resolve(true,true,query,report,nullptr,set_image);
    require(images.size()==replaced && cursor.image==other,"Link release replaced another cursor owner's image.");
    cursor={true,0,image,0};
    require(link.resolve(true,true,query,report,hand,set_image) && images.size()==replaced,
        "A hidden system cursor was changed instead of using the software cursor.");
    cursor={true,CURSOR_SHOWING,image,0};link.resolve(true,true,query,report,hand,set_image);
    require(!link.resolve(false,true,query,report,nullptr,set_image) && cursor.image==image,
        "Closing the panel left its native link cursor behind.");
    link.resolve(true,true,query,report,hand,set_image);
    const auto unfocused=images.size();link.resolve(false,false,query,report,nullptr,set_image);
    require(images.size()==unfocused,"An inactive panel changed another application's cursor.");
    twinmeleon::software_cursor_control guarded;
    std::vector<char> sequence;
    const auto publish=[&](HCURSOR value){sequence.push_back(value?'H':'-');};
    const auto set_guarded=[&](HCURSOR value){sequence.push_back('S');set_image(value);};
    cursor={true,CURSOR_SHOWING,image,0};
    guarded.resolve(true,true,query,report,hand,set_guarded,publish);
    require(sequence==std::vector<char>{'H','S'},"The retained shape was not published before its first application.");
    sequence.clear();guarded.resolve(true,true,query,report,nullptr,set_guarded,publish);
    require(sequence==std::vector<char>{'-','S'} && cursor.image==image,"The link guard was not released before restoring the native cursor.");
    std::cout << "System cursor visibility, suppression and query error tests passed.\n";
}
