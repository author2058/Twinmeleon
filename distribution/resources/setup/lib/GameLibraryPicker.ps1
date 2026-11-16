# The scanner runs on entry/refresh; typing filters the current in-memory snapshot.
function Find-TmlnLibraryGames($Games,[string]$Query) {
    $needle=[regex]::Replace($Query,'[^\p{L}\p{N}]','')
    foreach($game in $Games){
        $haystack=[regex]::Replace(($game.name+' '+$game.platform+' '+$game.directory),'[^\p{L}\p{N}]','')
        if(!$needle -or $haystack.IndexOf($needle,[StringComparison]::OrdinalIgnoreCase) -ge 0){$game}
    }
}
function Select-TmlnInstalledGame {
    $read={
        param($previous)
        Show-TmlnProcessing 'operation.readGames'
        $catalog=Get-TmlnGameLibrary
        Select-TmlnInstalledGameCore $catalog $previous
    }
    if($script:TwmnNavigation){Invoke-TwmnNavigationInput 'installed-game' $read}else{(& $read $null).value}
}
function Select-TmlnInstalledGameCore($Catalog,$Previous) {
    $query='';$selected=0;$first=0;$issuesMode=$false
    $foreground=[Console]::ForegroundColor;$background=[Console]::BackgroundColor;$cursor=[Console]::CursorVisible
    try{
        while($true){
            Set-TwmnNavigationDetails @((Get-TwmnString 'library.title'))
            Show-TwmnNavigationPage -ReservedRows 8
            $top=[Console]::CursorTop;$width=[Console]::BufferWidth-1
            $pageSize=[Math]::Max(1,[Math]::Min(10,[Console]::WindowHeight-$top-8))
            $items=@(if($issuesMode){$Catalog.issues}else{Find-TmlnLibraryGames $Catalog.games $query})
            if($Previous -and !$query -and !$issuesMode){
                for($i=0;$i -lt $items.Count;$i++){if($items[$i].directory -ieq $Previous.value){$selected=$i;break}}
                $Previous=$null
            }
            $rows=$pageSize+7
            for($i=0;$i -lt $rows;$i++){[Console]::WriteLine()}
            $top=[Console]::CursorTop-$rows
            [Console]::CursorVisible=$false
            $redraw=$true
            while($true){
                if($redraw){
                    $selected=[Math]::Max(0,[Math]::Min($selected,$items.Count-1))
                    if($selected -lt $first){$first=$selected}
                    if($selected -ge $first+$pageSize){$first=$selected-$pageSize+1}
                    $labels=[Collections.Generic.List[string]]::new()
                    $labels.Add($(if($issuesMode){Get-TwmnString 'library.readProblems'}else{Get-TwmnString 'library.search' @($query)}))
                    $labels.Add($(if($issuesMode){Get-TwmnString 'library.issueCount' @($items.Count)}else{Get-TwmnString 'library.summary' @($items.Count,$Catalog.games.Count,$Catalog.issues.Count)}))
                    for($row=0;$row -lt $pageSize;$row++){
                        $index=$first+$row;$label=''
                        if($index -lt $items.Count){
                            $entry=$items[$index]
                            $label=if($issuesMode){$entry.platform+': '+$entry.message}else{$entry.name+' ['+$entry.platform+']'}
                            $label=$(if($index -eq $selected){' > '}else{'   '})+$label
                        }elseif(!$items.Count -and !$row){$label=Get-TwmnString $(if($issuesMode){'library.noReadProblems'}else{'library.empty'})}
                        $labels.Add($label)
                    }
                    $labels.Add('')
                    $detail=if($items.Count){if($issuesMode){$items[$selected].path}else{$items[$selected].directory}}else{''}
                    $labels.Add($detail)
                    $labels.Add((Get-TwmnString 'library.hint'))
                    for($row=0;$row -lt $rows;$row++){
                        [Console]::SetCursorPosition(0,$top+$row)
                        [Console]::ForegroundColor=$foreground;[Console]::BackgroundColor=$background
                        [Console]::Write(' '*$width);[Console]::SetCursorPosition(0,$top+$row)
                        if($items.Count -and $row -ge 2 -and $row -lt 2+$pageSize -and $first+$row-2 -eq $selected){
                            [Console]::ForegroundColor=[ConsoleColor]::White;[Console]::BackgroundColor=[ConsoleColor]::DarkCyan
                        }elseif($row -eq 1 -or $row -gt $pageSize+2){[Console]::ForegroundColor=[ConsoleColor]::DarkGray}
                        if($row -lt $labels.Count){[Console]::Write((Get-TwmnConsoleLabel ([regex]::Replace($labels[$row],'[\x00-\x1f\x7f]',' ')) $width))}
                    }
                    [Console]::ForegroundColor=$foreground;[Console]::BackgroundColor=$background
                    $redraw=$false
                }
                $key=[Console]::ReadKey($true)
                switch($key.Key){
                    'Escape' {if($issuesMode){$issuesMode=$false;break};return [pscustomobject]@{value='';label='';cancelled=$true}}
                    'Enter' {
                        if($issuesMode){$issuesMode=$false;break}
                        if($items.Count){$entry=$items[$selected];return [pscustomobject]@{value=$entry.directory;label=($entry.name+' ['+$entry.platform+']');cancelled=$false}}
                    }
                    'F5' {Show-TmlnProcessing 'operation.readGames';$Catalog=Get-TmlnGameLibrary -Refresh;$issuesMode=$false;$selected=0;$first=0;break}
                    'F6' {$issuesMode=!$issuesMode;$selected=0;$first=0;break}
                    'UpArrow' {$selected=[Math]::Max(0,$selected-1);$redraw=$true}
                    'DownArrow' {$selected=[Math]::Min($items.Count-1,$selected+1);$redraw=$true}
                    'PageUp' {$selected=[Math]::Max(0,$selected-$pageSize);$redraw=$true}
                    'PageDown' {$selected=[Math]::Min($items.Count-1,$selected+$pageSize);$redraw=$true}
                    'Home' {$selected=0;$redraw=$true}
                    'End' {$selected=[Math]::Max(0,$items.Count-1);$redraw=$true}
                    'Backspace' {if(!$issuesMode -and $query.Length){$query=$query.Substring(0,$query.Length-1);break}}
                    default {if(!$issuesMode -and ![char]::IsControl($key.KeyChar)){$query+=$key.KeyChar;break}}
                }
                if($key.Key -in @('F5','F6') -or (($key.Key -in @('Enter','Escape')) -and !$issuesMode)){break}
                $nextItems=@(if($issuesMode){$Catalog.issues}else{Find-TmlnLibraryGames $Catalog.games $query})
                if(($nextItems.Count -ne $items.Count) -or ($key.Key -eq 'Backspace') -or ![char]::IsControl($key.KeyChar)){$items=$nextItems;$selected=0;$first=0;$redraw=$true}
            }
        }
    }finally{[Console]::ForegroundColor=$foreground;[Console]::BackgroundColor=$background;[Console]::CursorVisible=$cursor}
}
