/*
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

document = $.setup(protos, handlers);
if (document !== null && $.page("type") !== "text/html")
	makeXML(document, $.page("type"));

})
