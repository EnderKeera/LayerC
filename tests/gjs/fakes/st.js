// gi://St stand-in for test_extension.js.
import {Bin, Label, Widget} from './shell.js';

// St scales the CSS lengths of every widget by this factor.
export const themeContext = {scale_factor: 1};
const ThemeContext = {get_for_stage: () => themeContext};

export default {Bin, Label, ThemeContext, Widget};
