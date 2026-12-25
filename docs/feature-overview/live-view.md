# Live Viewer

The Live Viewer is a tool that allows you to search, view, edit & watch the properties of every object making it very powerful for debugging mods or figuring out how values are changed during runtime. Note however that it cannot show unreflected data.

In order to see it, you must make sure that the following configuration settings are set to 1:
- `GuiConsoleEnabled`
- `GuiConsoleVisible`

**If you are having any issues seeing the window, for example if it opens as blanked out/white, you can change the `GraphicsAPI` setting, for example to `dx11`.**

Sometimes the font is too small to easily see (particularly on larger resolutions). You can edit the `GuiConsoleFontScaling` setting to change this.

![live-viewer](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/221ccc8c-b49f-47a5-81b5-59dbbe85cbd1)

You can right-click the search bar to show options.

![live-viewer search options](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/11612a38-0d00-4700-8a41-f6649c8174c0)



| Setting                  | Explanation                                                                                                                                                                                                                                                                          |
|--------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Refresh search           | Refreshes the search results.                                                                                                                                                                                                                                                        |
| Save filters             | Saves the current search filters to `working directory/liveview/filters.meta.json`. Saved filters are loaded when the game is next launched.                                                                                                                                         |
| Apply when not searching | Applies the filters while not searching for any objects by name.                                                                                                                                                                                                                     |
| Include inheritance      | Includes any child objects of any search results.                                                                                                                                                                                                                                    |
| Instances only           | Only includes object instances. These are objects present in the level as part of actors (actors themselves, widgets, components etc.), and their properties are a reflection of the real-time values. Examples include `<package name>_C` or `<package name>_C_<some instance id>`. |
| Non-instances only       | Only includes the default state of object packages, which are loaded in memory but are not present in the level. You cannot change the values of these properties.                                                                                                                   |
| CDOs only                | Only includes the class default objects (CDOs), which are the reflected properties inherited by non-instances from a UClass object. Examples include `<full path>_GEN_VARIABLE` or `<package path>.Default__<package name>`.                                                         |
| Include CDOs             | Includes CDOs in any of your search criteria.                                                                                                                                                                                                                                        |
| Use Regex for search     | Allows you to use regex to make more specific searches.                                                                                                                                                                                                                              |
| Match Memory Address     | When the search is a valid hexadecimal memory address, include the object at that address, or with a property at that address, in the results.                                                                                                                                       |
| Exclude class names      | Allows you to exclude specific class names, e.g., `CanvasPanelSlot` or `StaticMeshComponent`. Comma seperated list, e.g., `CanvasPanelSlot, StaticMeshComponent,Package , Function`.                                                                                                 | 
| Include class names      | Accessible by exclude class names dropdown. Allows you to include only specific class names, e.g., `CanvasPanelSlot` or `StaticMeshComponent`. Comma seperated list, e.g., `CanvasPanelSlot, StaticMeshComponent,Package , Function`.                                                |
| Has property             | Finds objects only if they have a property of a specific name, e.g., `Player Name`. This setting is applied only if you have entered any value in the search bar.                                                                                                                    |
| Has property type        | Finds objects only if they have a property of a specific type, such as `BoolProperty` or `MulticastInlineDelegateProperty`.                                                                                                                                                          |
| Function parameter flags | Clicking on this checkbox opens a new popup. Allows you to select any number of flags to filter functions by and whether or not you want it to use your selected flags to check for the return flag                                                                                  |

In the property viewer pane at the bottom, there are several sub-controls:
- `<<` which goes backwards through your history.
- `>>` which goes forwards through your history.
- `Find functions` which opens a window to search for and call any functions associated with this object and any of its children. You can use this to test calling functions in-game without having to write any code.
- `Find references` which opens a window that lists every object that holds a reference to this object. See [Find references](#find-references).

![property view controls](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/551f9efd-5a68-4e7b-b11c-5fa72955768f)
![find functions](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/58ec56ac-d4b9-402b-9f64-9e41c8270bb5)

## Find references

The `Find references` button in the property viewer pane, and the option with the same name when right-clicking an object, search for every object that holds a reference to the object. The search is spread out over many frames so that the game keeps running, and references are added to the list as they are found.

Each reference shows the property that holds it, for example `Inventory.Items[3].Owner`. If other elements of the same array, set or map hold the same reference, only the first is listed, together with how many more there are. Each reference is one of the following kinds:

| Kind      | Explanation                                                                                                   |
|-----------|---------------------------------------------------------------------------------------------------------------|
| Strong    | An object or class property, including those in structs, arrays, sets, maps, optionals and data table rows.   |
| Weak      | A weak object property.                                                                                       |
| Soft      | A soft object or soft class property, or a soft object path. It is found even if it hasn't been resolved yet. |
| Lazy      | A lazy object property.                                                                                       |
| Interface | An interface property.                                                                                        |
| Delegate  | A delegate that is bound to the object. The name of the bound function is shown after the property.           |
| Script    | A function or class that uses the object in its bytecode, or as the type of a property if it isn't native.    |
| Outer     | An object that is inside of the object.                                                                       |

Click a reference to select the object that holds it, or right-click it to copy its details or to find the references to that object instead. Objects that have been destroyed since the search are greyed out.

References that are only held by native code, and not by a property, can't be found.

## Watches

You can right click most property types, and functions, to add a watch.

![add watch](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/ea7d8a0f-4966-44bc-a08d-7a197e4e6195)

To view your watches, go into the watches tab. 

Click the plus buttons on the left of each watch to expand the values box.

![expand watch values](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/992eb214-304c-428a-b173-920511faf4e0)

On the left side of the watch, there are two checkboxes:
- Enable/disable watch
- Write the watch to a file. If this is enabled, when you close the game, the values from your watche will be saved as a text file in `working directory/watches/`.

On the right side of the watch, there is an option to save the watch which will be automatically re-added when you restart the game. This data is stored inside of `working directory/watches/watches.meta.json`

![save watch](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/8b223d1d-a77f-4222-b287-89da12529c89)
![method of watch re-aquisition](https://github.com/UE4SS-RE/RE-UE4SS/assets/84156063/6cea33d9-73ae-416c-9943-e71553a6433d)

### Context Menu

Right-clicking any row in the Watches table brings up a context menu with the following options:
- **Remove Watch**: Removes the watch entry, unhooks it if it is a function watch, and updates `watches.meta.json` if it was saved to disk.
- **Clear History**: Clears the recorded value history for that watch.

## Data tables

When a data table is selected, the pane at the bottom has two tabs. `Rows` shows the table itself, and `Details` shows what the pane shows for other objects, such as the flags and properties.

- Click a row to show all of its values below the table, including the values inside structs, arrays, sets and maps.
- Double-click a value to edit it in the table. Press `Enter` to apply the new value or `Escape` to cancel. Double-clicking a bool switches it, and double-clicking an enum opens a list of its values.
- Double-click the name of a row to rename it.
- Click a column header to sort the rows. Right-click a header to choose which columns to show.

Above the table are these controls:
- `Add row` adds a row with the default values of the row struct.
- `Copy as CSV` copies the rows that match the filter, in the format that the Unreal editor can import.
- The filter only shows the rows with a matching name. Enable `Search values` to search the values as well.
- `Open in window` shows the table in a window of its own, which stays open when you select another object.

Right-clicking a row brings up a context menu with the following options:
- **Edit value**: Edits the value that you clicked.
- **Copy value**: Copies the value that you clicked.
- **Go to object**: Selects the object that the value refers to. Only available for object properties.
- **Duplicate row**: Adds a copy of the row with a new name.
- **Rename row**: Changes the name of the row.
- **Remove row**: Removes the row from the table.
- **Copy row name**: Copies the name of the row.

Structs, arrays, sets and maps are written in Unreal's text format, for example `(X=1.0,Y=2.0,Z=3.0)`. If a value isn't valid, the row keeps its old value and the reason is shown above the table.

Only the table in memory is changed, so all changes are lost when the game is closed or loads the table again. A game can also copy values out of a table when it starts, and changing the table afterwards has no effect on those copies.

Be careful with removing rows. The game could crash if it's still using the row.
